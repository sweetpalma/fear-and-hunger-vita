#pragma once

#include "canvas2d.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;
struct SDL_FRect;

class Renderer {
public:
    struct Quad {
        float sx, sy, sw, sh;
        float dx, dy, dw, dh;
    };

    struct Light {
        float x, y, radius;
        uint8_t r, g, b;
    };

    Renderer() = default;
    ~Renderer();

    bool init(int logical_w, int logical_h, bool headless);
    void shutdown();

    void begin_frame();
    void draw_canvas(int canvas_id, const Canvas2D& canvas,
                     float sx, float sy, float sw, float sh,
                     float dx, float dy, float dw, float dh,
                     float alpha, float rotation_rad,
                     float pivot_x, float pivot_y,
                     uint32_t tint_rgb, int blend_mode);
    void draw_canvas_batch(int canvas_id, const Canvas2D& canvas,
                           const Quad* quads, size_t count, float alpha);
    void draw_solid_rect(float x, float y, float w, float h, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void draw_solid_rects_batch(const SDL_FRect* rects, size_t count, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void draw_lightmap(uint8_t amb_r, uint8_t amb_g, uint8_t amb_b, const Light* lights, size_t count);
    void end_frame();

    void release_texture(int canvas_id);
    bool dump_frame_bmp(const std::string& path) const;

    int logical_width() const { return logical_w_; }
    int logical_height() const { return logical_h_; }
    bool is_headless() const { return headless_; }

private:
    struct CachedTex {
        SDL_Texture* tex = nullptr;
        int w = 0;
        int h = 0;
        PixelFormat fmt = PixelFormat::RGBA8888;
        uint64_t version = 0;
        uint64_t last_used_frame = 0;
        size_t bytes = 0;
    };

    SDL_Texture* sync_texture(int canvas_id, const Canvas2D& canvas);
    bool evict_oldest_texture(int keep_canvas_id);
    void evict_textures_if_needed(size_t extra_bytes = 0, int keep_canvas_id = -1);

    bool headless_ = false;
    int logical_w_ = 816;
    int logical_h_ = 624;
    uint64_t frame_num_ = 0;
    size_t vram_bytes_ = 0;
#ifdef PLATFORM_VITA
    static constexpr size_t kMaxVramBytes = 18 * 1024 * 1024; // 18 MB budget (leaves headroom for vitaGL + audio in Scene_Battle)
#else
    static constexpr size_t kMaxVramBytes = 64 * 1024 * 1024;
#endif

    SDL_Window* window_ = nullptr;
    SDL_Renderer* sdl_renderer_ = nullptr;
    SDL_Texture* target_tex_ = nullptr;
    SDL_Texture* lightmap_tex_ = nullptr;
    SDL_Texture* glow_tex_ = nullptr;
    int lightmap_w_ = 0, lightmap_h_ = 0;
    int present_x_ = 0, present_y_ = 0, present_w_ = 816, present_h_ = 624;
    std::unordered_map<int, CachedTex> tex_cache_;

    // Headless software framebuffer (RGBA8888)
    std::vector<uint8_t> fb_;
};
