#include "audio.h"
#include "platform.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

AudioEngine::~AudioEngine() {
    shutdown();
}

bool AudioEngine::init(bool headless) {
    headless_ = headless;
    if (headless_) return true;

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
        platform::log_error("SDL_InitSubSystem(AUDIO) failed: %s", SDL_GetError());
        return false;
    }

    SDL_AudioSpec want{}, have{};
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = &AudioEngine::sdl_callback;
    want.userdata = this;

    dev_id_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (dev_id_ == 0) {
        platform::log_error("SDL_OpenAudioDevice failed: %s", SDL_GetError());
        return false;
    }
    scratch_.resize(4096 * 2);
    SDL_PauseAudioDevice(dev_id_, 0);
    platform::log_info("Audio initialized (44100Hz stereo streaming)");
    return true;
}

void AudioEngine::close_sound(Sound& s) {
    if (s.vorbis) {
        stb_vorbis_close(s.vorbis);
        s.vorbis = nullptr;
    }
}

void AudioEngine::shutdown() {
    if (dev_id_ != 0) {
        SDL_CloseAudioDevice(dev_id_);
        dev_id_ = 0;
    }
    std::lock_guard<std::mutex> lock(mu_);
    for (auto& kv : sounds_) close_sound(kv.second);
    sounds_.clear();
}

int AudioEngine::load(const std::string& full_path) {
    if (headless_) return next_id_++;

    std::vector<uint8_t> bytes;
    if (!platform::read_file_bytes(full_path, bytes) || bytes.empty()) {
        return 0;
    }

    int err = 0;
    stb_vorbis* v = stb_vorbis_open_memory(bytes.data(), static_cast<int>(bytes.size()), &err, nullptr);
    if (!v) {
        platform::log_error("stb_vorbis_open_memory failed (%d) for %s", err, full_path.c_str());
        return 0;
    }
    stb_vorbis_info info = stb_vorbis_get_info(v);
    stb_vorbis_close(v);

    Sound s;
    s.ogg_data = std::move(bytes);
    s.channels = info.channels > 0 ? info.channels : 2;
    s.sample_rate = info.sample_rate > 0 ? static_cast<int>(info.sample_rate) : 44100;

    // Re-open bound to s.ogg_data's final buffer address inside the map
    std::lock_guard<std::mutex> lock(mu_);
    // Evict old stopped sounds if cache grows large (keeps Vita RAM tight)
    if (sounds_.size() > 24) {
        for (auto it = sounds_.begin(); it != sounds_.end(); ) {
            if (!it->second.playing) {
                close_sound(it->second);
                it = sounds_.erase(it);
                if (sounds_.size() <= 16) break;
            } else {
                ++it;
            }
        }
    }
    int id = next_id_++;
    auto& stored = sounds_[id];
    stored = std::move(s);
    stored.vorbis = stb_vorbis_open_memory(stored.ogg_data.data(),
                                           static_cast<int>(stored.ogg_data.size()),
                                           &err, nullptr);
    if (!stored.vorbis) {
        sounds_.erase(id);
        return 0;
    }
    return id;
}

void AudioEngine::play(int id, bool loop, float volume, float pitch, float pan, float offset_sec) {
    if (headless_) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it == sounds_.end() || !it->second.vorbis) return;
    auto& s = it->second;
    s.loop = loop;
    s.volume = std::max(0.0f, std::min(2.0f, volume));
    s.pitch = std::max(0.25f, std::min(4.0f, pitch));
    s.pan = std::max(-1.0f, std::min(1.0f, pan));
    if (offset_sec > 0.01f) {
        unsigned int target = static_cast<unsigned int>(offset_sec * s.sample_rate);
        stb_vorbis_seek(s.vorbis, target);
        s.played_frames = target;
    } else {
        stb_vorbis_seek_start(s.vorbis);
        s.played_frames = 0;
    }
    s.playing = true;
}

void AudioEngine::stop(int id) {
    if (headless_) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it != sounds_.end()) it->second.playing = false;
}

void AudioEngine::update(int id, float volume, float pitch, float pan) {
    if (headless_) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it == sounds_.end()) return;
    it->second.volume = std::max(0.0f, std::min(2.0f, volume));
    it->second.pitch = std::max(0.25f, std::min(4.0f, pitch));
    it->second.pan = std::max(-1.0f, std::min(1.0f, pan));
}

void AudioEngine::unload(int id) {
    if (headless_) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it != sounds_.end()) {
        close_sound(it->second);
        sounds_.erase(it);
    }
}

float AudioEngine::get_position(int id) {
    if (headless_) return 0.0f;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it == sounds_.end() || it->second.sample_rate <= 0) return 0.0f;
    return static_cast<float>(it->second.played_frames) / static_cast<float>(it->second.sample_rate);
}

void AudioEngine::sdl_callback(void* userdata, uint8_t* stream, int len) {
    auto* self = static_cast<AudioEngine*>(userdata);
    std::memset(stream, 0, static_cast<size_t>(len));
    self->mix(reinterpret_cast<int16_t*>(stream), len / 4);
}

void AudioEngine::mix(int16_t* out, int frames) {
    std::lock_guard<std::mutex> lock(mu_);
    if (static_cast<int>(scratch_.size()) < frames * 2) {
        scratch_.resize(static_cast<size_t>(frames) * 2);
    }

    std::vector<float> acc(static_cast<size_t>(frames) * 2, 0.0f);

    for (auto& kv : sounds_) {
        auto& s = kv.second;
        if (!s.playing || !s.vorbis) continue;

        int decoded_total = 0;
        while (decoded_total < frames) {
            int want = frames - decoded_total;
            int got = stb_vorbis_get_samples_short_interleaved(
                s.vorbis, 2, scratch_.data() + decoded_total * 2, want * 2);
            if (got <= 0) {
                if (s.loop) {
                    stb_vorbis_seek_start(s.vorbis);
                    s.played_frames = 0;
                    got = stb_vorbis_get_samples_short_interleaved(
                        s.vorbis, 2, scratch_.data() + decoded_total * 2, want * 2);
                    if (got <= 0) { s.playing = false; break; }
                } else {
                    s.playing = false;
                    break;
                }
            }
            decoded_total += got;
            s.played_frames += static_cast<uint64_t>(got);
        }

        float gain_l = s.volume * std::min(1.0f, 1.0f - s.pan);
        float gain_r = s.volume * std::min(1.0f, 1.0f + s.pan);
        for (int i = 0; i < decoded_total; ++i) {
            acc[i * 2 + 0] += (scratch_[i * 2 + 0] / 32768.0f) * gain_l;
            acc[i * 2 + 1] += (scratch_[i * 2 + 1] / 32768.0f) * gain_r;
        }
    }

    for (int i = 0; i < frames * 2; ++i) {
        float v = std::max(-1.0f, std::min(1.0f, acc[i]));
        out[i] = static_cast<int16_t>(v * 32767.0f);
    }
}
