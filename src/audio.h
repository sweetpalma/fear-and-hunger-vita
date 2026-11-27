#pragma once

#include <cstdint>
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
    float get_position(int id);

private:
    struct Sound {
        std::vector<uint8_t> ogg_data; // compressed OGG stays small (~1-8 MB vs ~45-90 MB PCM)
        stb_vorbis* vorbis = nullptr;
        int channels = 2;
        int sample_rate = 44100;
        bool playing = false;
        bool loop = false;
        uint64_t played_frames = 0;
        float volume = 1.0f;
        float pitch = 1.0f;
        float pan = 0.0f;
    };

    static void sdl_callback(void* userdata, uint8_t* stream, int len);
    void mix(int16_t* out, int frames);
    void close_sound(Sound& s);

    bool headless_ = false;
    uint32_t dev_id_ = 0;
    int next_id_ = 1;
    std::mutex mu_;
    std::unordered_map<int, Sound> sounds_;
    std::vector<int16_t> scratch_;
};
