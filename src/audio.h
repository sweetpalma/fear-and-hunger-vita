#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct stb_vorbis;

class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine();

    bool init(bool headless);
    void shutdown();

    int load(const std::string& full_path);
    void play(int id, bool loop, float volume, float pitch, float pan, float offset_sec);
    void stop(int id);
    void update(int id, float volume, float pitch, float pan);
    void unload(int id);
    bool is_playing(int id);
    float get_position(int id);
    size_t memory_bytes() const;

private:
    struct Sound {
        std::shared_ptr<const std::vector<uint8_t>> ogg_data;
        stb_vorbis* vorbis = nullptr;
        int channels = 2;
        int sample_rate = 44100;
        bool playing = false;
        bool loop = false;
        uint64_t played_frames = 0;
        uint64_t last_used_seq = 0;
        float volume = 1.0f;
        float pitch = 1.0f;
        float pan = 0.0f;
        // Resampler state (for non-44.1kHz files or pitch != 1.0)
        double frac_pos = 0.0;
        int16_t tail[8] = {}; // up to 4 leftover stereo frames for seamless boundary interpolation
        int tail_frames = 0;
    };

    struct SeCacheEntry {
        std::shared_ptr<const std::vector<uint8_t>> data;
        uint64_t last_used_seq = 0;
    };

    static void sdl_callback(void* userdata, uint8_t* stream, int len);
    void mix(int16_t* out, int frames);
    void close_sound(Sound& s);
    void evict_stopped_locked();

    bool headless_ = false;
    uint32_t dev_id_ = 0;
    int out_freq_ = 44100;
    int next_id_ = 1;
    uint64_t seq_ = 1;
    mutable std::mutex mu_;
    std::unordered_map<int, std::unique_ptr<Sound>> sounds_;
    std::unordered_map<std::string, SeCacheEntry> se_cache_;
    size_t se_cache_bytes_ = 0;
    std::vector<int16_t> scratch_;
    std::vector<float> acc_;
};
