#include "audio.h"
#include "platform.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <unordered_set>

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

static constexpr size_t kSeCacheMaxFileBytes = 256 * 1024;       // Cache small SEs (<= 256 KB)
#ifdef PLATFORM_VITA
static constexpr size_t kSeCacheMaxTotalBytes = 2 * 1024 * 1024; // 2 MB cap for cached SE OGGs on Vita
static constexpr size_t kSeCacheMaxEntries = 32;
static constexpr size_t kStoppedMaxBytes = 0;                    // Free stopped BGMs immediately on Vita
#else
static constexpr size_t kSeCacheMaxTotalBytes = 4 * 1024 * 1024;
static constexpr size_t kSeCacheMaxEntries = 48;
static constexpr size_t kStoppedMaxBytes = 8 * 1024 * 1024;
#endif
static constexpr size_t kMaxSounds = 24;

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
#ifdef PLATFORM_VITA
    // 2048 frames (~46.4ms, multiple of 64 as required by sceAudioOutOpenPort) prevents underruns on map loads
    want.samples = 2048;
#else
    want.samples = 1024;
#endif
    want.callback = &AudioEngine::sdl_callback;
    want.userdata = this;

    dev_id_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (dev_id_ == 0) {
        platform::log_error("SDL_OpenAudioDevice failed: %s", SDL_GetError());
        return false;
    }
    out_freq_ = have.freq > 0 ? have.freq : 44100;
    size_t max_frames = static_cast<size_t>(std::max<int>(have.samples, 2048));
    // Allocate enough scratch for up to 4x pitch resampling without ever allocating in the audio callback
    scratch_.resize((max_frames * 4 + 16) * 2);
    acc_.resize(max_frames * 2);

    SDL_PauseAudioDevice(dev_id_, 0);
    platform::log_info("Audio initialized (%dHz %dch samples=%u streaming)",
                       out_freq_, static_cast<int>(have.channels), static_cast<unsigned>(have.samples));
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
    for (auto& kv : sounds_) {
        if (kv.second) close_sound(*kv.second);
    }
    sounds_.clear();
    se_cache_.clear();
    se_cache_bytes_ = 0;
}

void AudioEngine::evict_stopped_locked() {
    size_t stopped_bytes = 0;
    for (const auto& kv : sounds_) {
        const auto& s = kv.second;
        if (s && !s->playing && s->ogg_data) {
            // Only count non-shared (large BGM/BGS) buffers toward stopped byte budget
            if (s->ogg_data.use_count() == 1) {
                stopped_bytes += s->ogg_data->size();
            }
        }
    }

    while (sounds_.size() > kMaxSounds || stopped_bytes > kStoppedMaxBytes) {
        auto victim = sounds_.end();
        uint64_t oldest = UINT64_MAX;
        for (auto it = sounds_.begin(); it != sounds_.end(); ++it) {
            if (!it->second || it->second->playing) continue;
            if (it->second->last_used_seq < oldest) {
                oldest = it->second->last_used_seq;
                victim = it;
            }
        }
        if (victim == sounds_.end()) break;
        if (victim->second->ogg_data && victim->second->ogg_data.use_count() == 1) {
            size_t sz = victim->second->ogg_data->size();
            stopped_bytes = (stopped_bytes >= sz) ? (stopped_bytes - sz) : 0;
        }
        close_sound(*victim->second);
        sounds_.erase(victim);
    }
}

int AudioEngine::load(const std::string& full_path) {
    if (headless_) return next_id_++;

    try {
        std::shared_ptr<const std::vector<uint8_t>> ogg_ptr;
        {
            std::lock_guard<std::mutex> lock(mu_);
            // Evict stopped sounds BEFORE reading a potentially large BGM/ME into Newlib heap
            evict_stopped_locked();
            auto it = se_cache_.find(full_path);
            if (it != se_cache_.end()) {
                it->second.last_used_seq = seq_++;
                ogg_ptr = it->second.data;
            }
        }

        if (!ogg_ptr) {
            auto bytes = std::make_shared<std::vector<uint8_t>>();
            if (!platform::read_file_bytes(full_path, *bytes) || bytes->empty()) {
                return 0;
            }
            ogg_ptr = bytes;

            // Cache small SE files (footsteps, UI clicks, battle SFX) to avoid repeated game.pak reads
            if (bytes->size() <= kSeCacheMaxFileBytes) {
                std::lock_guard<std::mutex> lock(mu_);
                while ((se_cache_.size() >= kSeCacheMaxEntries ||
                        se_cache_bytes_ + bytes->size() > kSeCacheMaxTotalBytes) &&
                       !se_cache_.empty()) {
                    auto victim = se_cache_.begin();
                    for (auto it = se_cache_.begin(); it != se_cache_.end(); ++it) {
                        if (it->second.last_used_seq < victim->second.last_used_seq) {
                            victim = it;
                        }
                    }
                    se_cache_bytes_ -= victim->second.data->size();
                    se_cache_.erase(victim);
                }
                se_cache_[full_path] = SeCacheEntry{ogg_ptr, seq_++};
                se_cache_bytes_ += bytes->size();
            }
        }

        // Open stb_vorbis ONCE outside the audio mutex so loading an 8 MB BGM never stalls the audio callback
        int err = 0;
        stb_vorbis* v = stb_vorbis_open_memory(
            ogg_ptr->data(), static_cast<int>(ogg_ptr->size()), &err, nullptr);
        if (!v) {
            platform::log_error("stb_vorbis_open_memory failed (%d) for %s", err, full_path.c_str());
            return 0;
        }
        stb_vorbis_info info = stb_vorbis_get_info(v);

        auto s = std::make_unique<Sound>();
        s->ogg_data = std::move(ogg_ptr);
        s->vorbis = v;
        s->channels = info.channels > 0 ? info.channels : 2;
        s->sample_rate = info.sample_rate > 0 ? static_cast<int>(info.sample_rate) : 44100;

        std::lock_guard<std::mutex> lock(mu_);
        s->last_used_seq = seq_++;
        evict_stopped_locked();
        int id = next_id_++;
        sounds_[id] = std::move(s);
        return id;
    } catch (const std::bad_alloc&) {
        platform::log_error("AudioEngine::load: OOM loading %s", full_path.c_str());
        return 0;
    }
}

void AudioEngine::play(int id, bool loop, float volume, float pitch, float pan, float offset_sec) {
    if (headless_) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it == sounds_.end() || !it->second || !it->second->vorbis) return;
    auto& s = *it->second;
    s.loop = loop;
    s.volume = std::max(0.0f, std::min(2.0f, volume));
    s.pitch = std::max(0.25f, std::min(4.0f, pitch));
    s.pan = std::max(-1.0f, std::min(1.0f, pan));
    s.frac_pos = 0.0;
    s.tail_frames = 0;
    s.last_used_seq = seq_++;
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
    if (it != sounds_.end() && it->second) {
        it->second->playing = false;
        it->second->last_used_seq = seq_++;
#ifdef PLATFORM_VITA
        // Immediately reclaim stopped large BGM/BGS buffers (5-8.5 MB) before battle/map transitions
        if (it->second->ogg_data && it->second->ogg_data.use_count() == 1 &&
            it->second->ogg_data->size() > kSeCacheMaxFileBytes) {
            close_sound(*it->second);
            sounds_.erase(it);
        }
#endif
    }
}

void AudioEngine::update(int id, float volume, float pitch, float pan) {
    if (headless_) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it == sounds_.end() || !it->second) return;
    it->second->volume = std::max(0.0f, std::min(2.0f, volume));
    it->second->pitch = std::max(0.25f, std::min(4.0f, pitch));
    it->second->pan = std::max(-1.0f, std::min(1.0f, pan));
}

void AudioEngine::unload(int id) {
    if (headless_) return;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it != sounds_.end()) {
        if (it->second) close_sound(*it->second);
        sounds_.erase(it);
    }
}

bool AudioEngine::is_playing(int id) {
    if (headless_) return false;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    return (it != sounds_.end() && it->second && it->second->playing);
}

float AudioEngine::get_position(int id) {
    if (headless_) return 0.0f;
    std::lock_guard<std::mutex> lock(mu_);
    auto it = sounds_.find(id);
    if (it == sounds_.end() || !it->second || it->second->sample_rate <= 0) return 0.0f;
    return static_cast<float>(it->second->played_frames) / static_cast<float>(it->second->sample_rate);
}

size_t AudioEngine::memory_bytes() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::unordered_set<const void*> seen;
    size_t total = 0;
    for (const auto& kv : se_cache_) {
        if (kv.second.data && seen.insert(kv.second.data.get()).second) {
            total += kv.second.data->size();
        }
    }
    for (const auto& kv : sounds_) {
        if (kv.second && kv.second->ogg_data && seen.insert(kv.second->ogg_data.get()).second) {
            total += kv.second->ogg_data->size();
        }
    }
    return total;
}

void AudioEngine::sdl_callback(void* userdata, uint8_t* stream, int len) {
    auto* self = static_cast<AudioEngine*>(userdata);
    std::memset(stream, 0, static_cast<size_t>(len));
    self->mix(reinterpret_cast<int16_t*>(stream), len / 4);
}

void AudioEngine::mix(int16_t* out, int frames) {
    std::lock_guard<std::mutex> lock(mu_);
    if (static_cast<int>(acc_.size()) < frames * 2) {
        acc_.resize(static_cast<size_t>(frames) * 2);
    }
    std::fill(acc_.begin(), acc_.begin() + frames * 2, 0.0f);

    for (auto& kv : sounds_) {
        if (!kv.second) continue;
        auto& s = *kv.second;
        if (!s.playing || !s.vorbis) continue;

        double rate_ratio = (static_cast<double>(s.sample_rate) / static_cast<double>(out_freq_)) *
                            static_cast<double>(s.pitch);
        if (rate_ratio < 0.1) rate_ratio = 0.1;
        if (rate_ratio > 4.0) rate_ratio = 4.0;

        float gain_l = s.volume * std::min(1.0f, 1.0f - s.pan) * (1.0f / 32768.0f);
        float gain_r = s.volume * std::min(1.0f, 1.0f + s.pan) * (1.0f / 32768.0f);

        auto decode_frames = [&](int16_t* dst, int want_frames) -> int {
            int decoded_total = 0;
            while (decoded_total < want_frames) {
                int want = want_frames - decoded_total;
                int got = stb_vorbis_get_samples_short_interleaved(
                    s.vorbis, 2, dst + decoded_total * 2, want * 2);
                if (got <= 0) {
                    if (s.loop) {
                        stb_vorbis_seek_start(s.vorbis);
                        s.played_frames = 0;
                        got = stb_vorbis_get_samples_short_interleaved(
                            s.vorbis, 2, dst + decoded_total * 2, want * 2);
                        if (got <= 0) {
                            s.playing = false;
                            break;
                        }
                    } else {
                        s.playing = false;
                        break;
                    }
                }
                decoded_total += got;
                s.played_frames += static_cast<uint64_t>(got);
            }
            return decoded_total;
        };

        if (std::fabs(rate_ratio - 1.0) < 0.002) {
            // Fast 1:1 path (normal 44.1 kHz BGM / SE with pitch = 1.0)
            if (static_cast<int>(scratch_.size()) < frames * 2) {
                scratch_.resize(static_cast<size_t>(frames) * 2);
            }
            int decoded_total = 0;
            if (s.tail_frames > 0) {
                int take = std::min(s.tail_frames, frames);
                std::memcpy(scratch_.data(), s.tail, static_cast<size_t>(take) * 2 * sizeof(int16_t));
                decoded_total = take;
                int rem = s.tail_frames - take;
                if (rem > 0) {
                    std::memmove(s.tail, s.tail + take * 2, static_cast<size_t>(rem) * 2 * sizeof(int16_t));
                }
                s.tail_frames = rem;
            }
            if (decoded_total < frames) {
                decoded_total += decode_frames(scratch_.data() + decoded_total * 2, frames - decoded_total);
            }
            for (int i = 0; i < decoded_total; ++i) {
                acc_[i * 2 + 0] += static_cast<float>(scratch_[i * 2 + 0]) * gain_l;
                acc_[i * 2 + 1] += static_cast<float>(scratch_[i * 2 + 1]) * gain_r;
            }
            s.frac_pos = 0.0;
        } else {
            // Sample-accurate linear-interpolated resampler for non-44.1 kHz OGGs and pitch != 1.0
            double end_pos = s.frac_pos + static_cast<double>(frames) * rate_ratio;
            int need_total = static_cast<int>(std::floor(end_pos)) + 2;
            if (static_cast<int>(scratch_.size()) < need_total * 2) {
                scratch_.resize(static_cast<size_t>(need_total) * 2);
            }

            int base_offset = s.tail_frames;
            if (base_offset > 0) {
                std::memcpy(scratch_.data(), s.tail, static_cast<size_t>(base_offset) * 2 * sizeof(int16_t));
            }
            int need_new = std::max(0, need_total - base_offset);
            int decoded = (need_new > 0) ? decode_frames(scratch_.data() + base_offset * 2, need_new) : 0;
            int avail = base_offset + decoded;
            if (avail <= 0) {
                s.tail_frames = 0;
                continue;
            }

            double pos = s.frac_pos;
            for (int i = 0; i < frames; ++i) {
                int idx = static_cast<int>(pos);
                if (idx >= avail) break;
                int idx1 = (idx + 1 < avail) ? (idx + 1) : (avail - 1);
                float frac = static_cast<float>(pos - static_cast<double>(idx));
                float l = static_cast<float>(scratch_[idx * 2 + 0]) * (1.0f - frac) +
                          static_cast<float>(scratch_[idx1 * 2 + 0]) * frac;
                float r = static_cast<float>(scratch_[idx * 2 + 1]) * (1.0f - frac) +
                          static_cast<float>(scratch_[idx1 * 2 + 1]) * frac;
                acc_[i * 2 + 0] += l * gain_l;
                acc_[i * 2 + 1] += r * gain_r;
                pos += rate_ratio;
            }

            int consumed = static_cast<int>(std::floor(pos));
            if (consumed >= avail) {
                s.tail_frames = 0;
                s.frac_pos = 0.0;
            } else {
                int rem = std::min(avail - consumed, 4);
                std::memcpy(s.tail, scratch_.data() + consumed * 2, static_cast<size_t>(rem) * 2 * sizeof(int16_t));
                s.tail_frames = rem;
                s.frac_pos = pos - static_cast<double>(consumed);
            }
        }
    }

    for (int i = 0; i < frames * 2; ++i) {
        float v = std::max(-1.0f, std::min(1.0f, acc_[i]));
        out[i] = static_cast<int16_t>(v * 32767.0f);
    }
}
