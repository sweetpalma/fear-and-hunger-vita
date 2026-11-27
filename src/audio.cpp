#include "audio.h"
#include "platform.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>

extern "C" {
int stb_vorbis_decode_memory(const unsigned char* mem, int len, int* channels, int* sample_rate, short** output);
}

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
    SDL_PauseAudioDevice(dev_id_, 0);
    platform::log_info("Audio initialized (44100Hz stereo)");
    return true;
}

void AudioEngine::shutdown() {
    if (dev_id_ != 0) {
        SDL_CloseAudioDevice(dev_id_);
        dev_id_ = 0;
    }
    std::lock_guard<std::mutex> lock(mu_);
    sounds_.clear();
}

int AudioEngine::load(const std::string& full_path) {
    if (headless_) return next_id_++;

    std::vector<uint8_t> bytes;
    if (!platform::read_file_bytes(full_path, bytes)) {
        return 0;
    }

    int ch = 0, sr = 0;
    short* decoded = nullptr;
    int frames = stb_vorbis_decode_memory(bytes.data(), static_cast<int>(bytes.size()), &ch, &sr, &decoded);
    if (frames <= 0 || !decoded) {
        return 0;
    }

    Sound s;
    s.channels = ch;
    s.sample_rate = sr;
    s.pcm.assign(decoded, decoded + static_cast<size_t>(frames) * ch);
    std::free(decoded);

    std::lock_guard<std::mutex> lock(mu_);
    int id = next_id_++;
    sounds_[id] = std::move(s);
    return id;
}

void AudioEngine::play(int id, bool loop, float volume, float pitch, float pan, float offset_sec) {
    if (headless_) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it == sounds_.end()) return;
    auto& s = it->second;
    s.loop = loop;
    s.volume = std::max(0.0f, std::min(2.0f, volume));
    s.pitch = std::max(0.25f, std::min(4.0f, pitch));
    s.pan = std::max(-1.0f, std::min(1.0f, pan));
    s.cursor = std::max(0.0, static_cast<double>(offset_sec) * s.sample_rate);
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
    sounds_.erase(id);
}

float AudioEngine::get_position(int id) {
    if (headless_) return 0.0f;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it == sounds_.end() || it->second.sample_rate <= 0) return 0.0f;
    return static_cast<float>(it->second.cursor / it->second.sample_rate);
}

void AudioEngine::sdl_callback(void* userdata, uint8_t* stream, int len) {
    auto* self = static_cast<AudioEngine*>(userdata);
    std::memset(stream, 0, static_cast<size_t>(len));
    self->mix(reinterpret_cast<int16_t*>(stream), len / 4);
}

void AudioEngine::mix(int16_t* out, int frames) {
    std::lock_guard<std::mutex> lock(mu_);
    for (int f = 0; f < frames; ++f) {
        float mix_l = 0.0f, mix_r = 0.0f;
        for (auto& kv : sounds_) {
            auto& s = kv.second;
            if (!s.playing || s.pcm.empty()) continue;
            size_t total_frames = s.pcm.size() / static_cast<size_t>(s.channels);
            if (total_frames == 0) { s.playing = false; continue; }

            size_t idx = static_cast<size_t>(s.cursor);
            if (idx >= total_frames) {
                if (s.loop) {
                    s.cursor = std::fmod(s.cursor, static_cast<double>(total_frames));
                    idx = static_cast<size_t>(s.cursor);
                } else {
                    s.playing = false;
                    continue;
                }
            }

            float l = 0.0f, r = 0.0f;
            if (s.channels == 1) {
                l = r = s.pcm[idx] / 32768.0f;
            } else {
                l = s.pcm[idx * 2] / 32768.0f;
                r = s.pcm[idx * 2 + 1] / 32768.0f;
            }

            float gain_l = s.volume * std::min(1.0f, 1.0f - s.pan);
            float gain_r = s.volume * std::min(1.0f, 1.0f + s.pan);
            mix_l += l * gain_l;
            mix_r += r * gain_r;

            s.cursor += (static_cast<double>(s.sample_rate) / 44100.0) * s.pitch;
        }
        mix_l = std::max(-1.0f, std::min(1.0f, mix_l));
        mix_r = std::max(-1.0f, std::min(1.0f, mix_r));
        out[f * 2 + 0] = static_cast<int16_t>(mix_l * 32767.0f);
        out[f * 2 + 1] = static_cast<int16_t>(mix_r * 32767.0f);
    }
}
