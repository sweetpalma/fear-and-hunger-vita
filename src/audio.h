#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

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
    float get_position(int id);

private:
    struct Sound {
        std::vector<int16_t> pcm; // stereo 44100Hz interleaved
        int channels = 2;
        int sample_rate = 44100;
        bool playing = false;
        bool loop = false;
        double cursor = 0.0; // in frames
        float volume = 1.0f;
        float pitch = 1.0f;
        float pan = 0.0f;
    };

    static void sdl_callback(void* userdata, uint8_t* stream, int len);
    void mix(int16_t* out, int frames);

    bool headless_ = false;
    uint32_t dev_id_ = 0;
    int next_id_ = 1;
    std::mutex mu_;
    std::unordered_map<int, Sound> sounds_;
};
