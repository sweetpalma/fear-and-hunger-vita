#include "renderer.h"
#include "platform.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

Renderer::~Renderer() {
    shutdown();
}

bool Renderer::init(int logical_w, int logical_h, bool headless) {
    logical_w_ = logical_w;
    logical_h_ = logical_h;
    headless_ = headless;

    if (headless_) {
        fb_.assign(static_cast<size_t>(logical_w_) * static_cast<size_t>(logical_h_) * 4, 0);
        platform::log_info("Renderer initialized (headless %dx%d)", logical_w_, logical_h_);
        return true;
    }

    if (SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) < 0) {
        platform::log_error("SDL_InitSubSystem(VIDEO) failed: %s", SDL_GetError());
        return false;
    }

    int num_drivers = SDL_GetNumRenderDrivers();
    std::string drv_list;
    for (int i = 0; i < num_drivers; ++i) {
        SDL_RendererInfo di{};
        if (SDL_GetRenderDriverInfo(i, &di) == 0 && di.name) {
            if (!drv_list.empty()) drv_list += ", ";
            drv_list += di.name;
        }
    }
    platform::log_info("[BootProf] SDL2 render drivers (%d): [%s]", num_drivers, drv_list.c_str());

#ifdef PLATFORM_VITA
    // Prefer Vita's native GXM 2D renderer over vitaGL/OpenGLES for faster startup & 2D texture uploads
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "VITA gxm");
    int win_w = 960;
    int win_h = 544;
    uint32_t win_flags = SDL_WINDOW_SHOWN;
#else
    int win_w = logical_w_;
    int win_h = logical_h_;
    uint32_t win_flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
#endif

    window_ = SDL_CreateWindow("Fear & Hunger", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h, win_flags);
    if (!window_) {
        platform::log_error("SDL_CreateWindow failed: %s", SDL_GetError());
        return false;
    }

    sdl_renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);
    if (!sdl_renderer_) {
        sdl_renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    }
    if (!sdl_renderer_) {
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "");
        sdl_renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED);
    }
    if (!sdl_renderer_) {
        sdl_renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!sdl_renderer_) {
        platform::log_error("SDL_CreateRenderer failed: %s", SDL_GetError());
        return false;
    }

    // Create an exact 1:1 816x624 GPU render target so tiles/sprites draw at integer texel
    // centers (eliminates all tileset atlas bleeding lines when scaling to Vita's 960x544).
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    target_tex_ = SDL_CreateTexture(sdl_renderer_, SDL_PIXELFORMAT_ABGR8888,
                                    SDL_TEXTUREACCESS_TARGET, logical_w_, logical_h_);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0"); // nearest for all sprite/tileset textures

    if (target_tex_) {
        float sx = static_cast<float>(win_w) / logical_w_;
        float sy = static_cast<float>(win_h) / logical_h_;
        float scale = std::min(sx, sy);
        present_w_ = static_cast<int>(std::round(logical_w_ * scale));
        present_h_ = static_cast<int>(std::round(logical_h_ * scale));
        present_x_ = (win_w - present_w_) / 2;
        present_y_ = (win_h - present_h_) / 2;
    } else {
        SDL_RenderSetLogicalSize(sdl_renderer_, logical_w_, logical_h_);
    }

    SDL_SetRenderDrawBlendMode(sdl_renderer_, SDL_BLENDMODE_BLEND);
    SDL_RendererInfo rinfo{};
    SDL_GetRendererInfo(sdl_renderer_, &rinfo);
    platform::log_info("Renderer initialized (SDL2 driver=%s %dx%d -> logical %dx%d, targetTex=%s, maxTex=%dx%d)",
                       rinfo.name ? rinfo.name : "unknown",
                       win_w, win_h, logical_w_, logical_h_,
                       target_tex_ ? "yes" : "no",
                       rinfo.max_texture_width, rinfo.max_texture_height);
    return true;
}

void Renderer::shutdown() {
    for (auto& kv : tex_cache_) {
        if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
    }
    tex_cache_.clear();
    vram_bytes_ = 0;

    if (target_tex_) {
        SDL_DestroyTexture(target_tex_);
        target_tex_ = nullptr;
    }
    if (sdl_renderer_) {
        SDL_DestroyRenderer(sdl_renderer_);
        sdl_renderer_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
}

void Renderer::release_texture(int canvas_id) {
    auto it = tex_cache_.find(canvas_id);
    if (it != tex_cache_.end()) {
        if (it->second.tex) SDL_DestroyTexture(it->second.tex);
        vram_bytes_ = (vram_bytes_ >= it->second.bytes) ? (vram_bytes_ - it->second.bytes) : 0;
        tex_cache_.erase(it);
    }
}

bool Renderer::evict_oldest_texture(int keep_canvas_id) {
    auto oldest = tex_cache_.end();
    for (auto it = tex_cache_.begin(); it != tex_cache_.end(); ++it) {
        if (it->first == keep_canvas_id || !it->second.tex) continue;
        if (it->second.last_used_frame < frame_num_) {
            if (oldest == tex_cache_.end() || it->second.last_used_frame < oldest->second.last_used_frame) {
                oldest = it;
            }
        }
    }
    if (oldest == tex_cache_.end()) return false;
    SDL_DestroyTexture(oldest->second.tex);
    vram_bytes_ = (vram_bytes_ >= oldest->second.bytes) ? (vram_bytes_ - oldest->second.bytes) : 0;
    tex_cache_.erase(oldest);
    return true;
}

void Renderer::evict_textures_if_needed(size_t extra_bytes, int keep_canvas_id) {
    while (vram_bytes_ + extra_bytes > kMaxVramBytes && tex_cache_.size() > 4) {
        if (!evict_oldest_texture(keep_canvas_id)) break;
    }
}

SDL_Texture* Renderer::sync_texture(int canvas_id, const Canvas2D& canvas) {
    if (!sdl_renderer_ || canvas.width() <= 0 || canvas.height() <= 0) return nullptr;
    if (canvas.is_empty_transparent()) {
        release_texture(canvas_id);
        return nullptr;
    }

    // If this is a file-backed canvas not yet decoded (or its texture was evicted from VRAM),
    // ensure its metadata/pixels are loaded when creating or updating the GPU texture.
    auto it = tex_cache_.find(canvas_id);
    bool needs_upload = (it == tex_cache_.end() || !it->second.tex || it->second.version != canvas.version());
    if (needs_upload && !canvas.ensure_pixels_loaded()) {
        return nullptr;
    }

    int pw = canvas.phys_width();
    int ph = canvas.phys_height();
    if (pw <= 0 || ph <= 0) return nullptr;

    PixelFormat fmt = canvas.format();
    uint32_t sdl_fmt = SDL_PIXELFORMAT_ABGR8888;
    if (fmt == PixelFormat::RGB565) sdl_fmt = SDL_PIXELFORMAT_RGB565;
    else if (fmt == PixelFormat::RGBA4444) sdl_fmt = SDL_PIXELFORMAT_RGBA4444;
    size_t bpp = static_cast<size_t>(canvas.bytes_per_pixel());

    auto& entry = tex_cache_[canvas_id];
    if (!entry.tex || entry.w != pw || entry.h != ph || entry.fmt != fmt) {
        if (entry.tex) {
            SDL_DestroyTexture(entry.tex);
            entry.tex = nullptr;
            vram_bytes_ = (vram_bytes_ >= entry.bytes) ? (vram_bytes_ - entry.bytes) : 0;
            entry.bytes = 0;
        }
        size_t needed = static_cast<size_t>(pw) * static_cast<size_t>(ph) * bpp;
        evict_textures_if_needed(needed, canvas_id);

        if (tex_cache_.size() <= 5) {
            platform::log_info("sync_texture: CreateTexture id=%d (%dx%d bpp=%u)", canvas_id, pw, ph, static_cast<unsigned>(bpp));
        }
        SDL_Texture* tex = SDL_CreateTexture(sdl_renderer_, sdl_fmt,
                                             SDL_TEXTUREACCESS_STREAMING, pw, ph);
        // If VRAM is fragmented/full, evict older cached textures and retry
        while (!tex && evict_oldest_texture(canvas_id)) {
            tex = SDL_CreateTexture(sdl_renderer_, sdl_fmt,
                                    SDL_TEXTUREACCESS_STREAMING, pw, ph);
        }
        auto& cur = tex_cache_[canvas_id];
        if (!tex) {
            static uint64_t last_oom_frame = 0;
            if (frame_num_ > last_oom_frame + 60) {
                last_oom_frame = frame_num_;
                platform::log_error("SDL_CreateTexture(%dx%d) failed (vram=%.1f MB, cached=%u): %s",
                                    pw, ph,
                                    vram_bytes_ / (1024.0 * 1024.0),
                                    static_cast<unsigned>(tex_cache_.size()),
                                    SDL_GetError() ? SDL_GetError() : "unknown");
            }
            return nullptr;
        }
        cur.tex = tex;
        cur.w = pw;
        cur.h = ph;
        cur.fmt = fmt;
        cur.bytes = needed;
        cur.version = 0;
        vram_bytes_ += cur.bytes;
    }

    auto& cur = tex_cache_[canvas_id];
    if (cur.version != canvas.version()) {
        int pitch = pw * static_cast<int>(bpp);
        int dx = 0, dy = 0, dw = 0, dh = 0;
        bool has_dirty = canvas.consume_dirty_rect(dx, dy, dw, dh);
        if (cur.version == 0 || canvas.is_half_res() || !has_dirty || (dw == canvas.width() && dh == canvas.height())) {
            SDL_UpdateTexture(cur.tex, nullptr, canvas.pixels(), pitch);
        } else {
            SDL_Rect r{dx, dy, dw, dh};
            const uint8_t* ptr = canvas.pixels() + (static_cast<size_t>(dy) * pw + dx) * bpp;
            SDL_UpdateTexture(cur.tex, &r, ptr, pitch);
        }
        cur.version = canvas.version();
        // Deterministic CPU RAM eviction: once a file-backed texture is uploaded to GPU VRAM,
        // drop its duplicate CPU pixel buffer immediately! If ever evicted from VRAM or read by
        // software drawImage/getImageData later, Canvas2D::ensure_pixels_loaded() reloads it from game.pak.
        if (canvas.is_file_backed()) {
            canvas.unload_cpu_pixels();
        }
    }
    cur.last_used_frame = frame_num_;
    return cur.tex;
}

void Renderer::begin_frame() {
    ++frame_num_;
    if (headless_) {
        std::memset(fb_.data(), 0, fb_.size());
        return;
    }
    if (sdl_renderer_) {
        if (target_tex_) {
            SDL_SetRenderTarget(sdl_renderer_, target_tex_);
        }
        SDL_SetRenderDrawColor(sdl_renderer_, 0, 0, 0, 255);
        SDL_RenderClear(sdl_renderer_);
    }
}

void Renderer::draw_canvas(int canvas_id, const Canvas2D& canvas,
                           float sx, float sy, float sw, float sh,
                           float dx, float dy, float dw, float dh,
                           float alpha, float rotation_rad,
                           float pivot_x, float pivot_y,
                           uint32_t tint_rgb, int blend_mode) {
    if (alpha <= 0.001f || sw <= 0 || sh <= 0 || dw == 0 || dh == 0) return;

    uint8_t tr = static_cast<uint8_t>((tint_rgb >> 16) & 0xFF);
    uint8_t tg = static_cast<uint8_t>((tint_rgb >> 8) & 0xFF);
    uint8_t tb = static_cast<uint8_t>(tint_rgb & 0xFF);
    uint8_t a8 = static_cast<uint8_t>(std::max(0.0f, std::min(1.0f, alpha)) * 255.0f + 0.5f);

    if (headless_) {
        if (canvas.is_empty_transparent() || !canvas.ensure_pixels_loaded()) return;
        // Software blit into headless framebuffer (axis-aligned fast path)
        float abs_dw = std::abs(dw);
        float abs_dh = std::abs(dh);
        float x_start = dw >= 0 ? dx : dx + dw;
        float y_start = dh >= 0 ? dy : dy + dh;
        int x0 = std::max(0, static_cast<int>(std::floor(x_start)));
        int y0 = std::max(0, static_cast<int>(std::floor(y_start)));
        int x1 = std::min(logical_w_, static_cast<int>(std::ceil(x_start + abs_dw)));
        int y1 = std::min(logical_h_, static_cast<int>(std::ceil(y_start + abs_dh)));
        const uint8_t* spix = canvas.pixels();
        int cw = canvas.phys_width(), ch = canvas.phys_height();
        PixelFormat fmt = canvas.format();
        float hscale = canvas.is_half_res() ? 0.5f : 1.0f;
        for (int py = y0; py < y1; ++py) {
            int src_y = static_cast<int>((sy + ((py - y_start) / abs_dh) * sh) * hscale);
            if (src_y < 0 || src_y >= ch) continue;
            for (int px = x0; px < x1; ++px) {
                int src_x = static_cast<int>((sx + ((px - x_start) / abs_dw) * sw) * hscale);
                if (src_x < 0 || src_x >= cw) continue;
                uint8_t r8 = 0, g8 = 0, b8 = 0, a_px = 255;
                size_t idx = static_cast<size_t>(src_y) * cw + src_x;
                if (fmt == PixelFormat::RGBA8888) {
                    const uint8_t* sp = &spix[idx * 4];
                    r8 = sp[0]; g8 = sp[1]; b8 = sp[2]; a_px = sp[3];
                } else if (fmt == PixelFormat::RGB565) {
                    uint16_t v = 0; std::memcpy(&v, &spix[idx * 2], 2);
                    r8 = static_cast<uint8_t>(((v >> 11) & 0x1F) << 3);
                    g8 = static_cast<uint8_t>(((v >> 5) & 0x3F) << 2);
                    b8 = static_cast<uint8_t>((v & 0x1F) << 3);
                } else {
                    uint16_t v = 0; std::memcpy(&v, &spix[idx * 2], 2);
                    r8 = static_cast<uint8_t>(((v >> 12) & 0x0F) * 17);
                    g8 = static_cast<uint8_t>(((v >> 8) & 0x0F) * 17);
                    b8 = static_cast<uint8_t>(((v >> 4) & 0x0F) * 17);
                    a_px = static_cast<uint8_t>((v & 0x0F) * 17);
                }
                float sa = (a_px / 255.0f) * (a8 / 255.0f);
                if (sa <= 0.0f) continue;
                uint8_t sr = static_cast<uint8_t>((r8 * tr) / 255);
                uint8_t sg = static_cast<uint8_t>((g8 * tg) / 255);
                uint8_t sb = static_cast<uint8_t>((b8 * tb) / 255);
                uint8_t* dp = &fb_[(static_cast<size_t>(py) * logical_w_ + px) * 4];
                if (blend_mode == 1) { // ADD
                    dp[0] = static_cast<uint8_t>(std::min(255, static_cast<int>(dp[0] + sr * sa)));
                    dp[1] = static_cast<uint8_t>(std::min(255, static_cast<int>(dp[1] + sg * sa)));
                    dp[2] = static_cast<uint8_t>(std::min(255, static_cast<int>(dp[2] + sb * sa)));
                    dp[3] = 255;
                } else {
                    float inv = 1.0f - sa;
                    dp[0] = static_cast<uint8_t>(sr * sa + dp[0] * inv);
                    dp[1] = static_cast<uint8_t>(sg * sa + dp[1] * inv);
                    dp[2] = static_cast<uint8_t>(sb * sa + dp[2] * inv);
                    dp[3] = 255;
                }
            }
        }
        return;
    }

    if (canvas.is_empty_transparent()) return;
    SDL_Texture* tex = sync_texture(canvas_id, canvas);
    if (!tex) return;

    SDL_BlendMode sdl_blend = SDL_BLENDMODE_BLEND;
    if (blend_mode == 1) sdl_blend = SDL_BLENDMODE_ADD;
    else if (blend_mode == 2) sdl_blend = SDL_BLENDMODE_MOD;
    SDL_SetTextureBlendMode(tex, sdl_blend);
    SDL_SetTextureAlphaMod(tex, a8);
    SDL_SetTextureColorMod(tex, tr, tg, tb);

    float uv_scale = canvas.is_half_res() ? 0.5f : 1.0f;
    SDL_Rect src_rect{
        static_cast<int>(std::floor(sx * uv_scale)),
        static_cast<int>(std::floor(sy * uv_scale)),
        std::max(1, static_cast<int>(std::ceil(sw * uv_scale))),
        std::max(1, static_cast<int>(std::ceil(sh * uv_scale)))
    };

    SDL_RendererFlip flip = SDL_FLIP_NONE;
    if (dw < 0) {
        flip = static_cast<SDL_RendererFlip>(flip | SDL_FLIP_HORIZONTAL);
        dx += dw;
        dw = -dw;
    }
    if (dh < 0) {
        flip = static_cast<SDL_RendererFlip>(flip | SDL_FLIP_VERTICAL);
        dy += dh;
        dh = -dh;
    }

    SDL_FRect dst_rect{dx, dy, dw, dh};
    if (std::abs(rotation_rad) > 1e-4f || flip != SDL_FLIP_NONE) {
        SDL_FPoint center{pivot_x, pivot_y};
        double deg = static_cast<double>(rotation_rad) * (180.0 / 3.14159265358979323846);
        SDL_RenderCopyExF(sdl_renderer_, tex, &src_rect, &dst_rect, deg, &center, flip);
    } else {
        SDL_RenderCopyF(sdl_renderer_, tex, &src_rect, &dst_rect);
    }
}

void Renderer::draw_solid_rect(float x, float y, float w, float h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a == 0 || w <= 0 || h <= 0) return;
    if (headless_) {
        int x0 = std::max(0, static_cast<int>(std::floor(x)));
        int y0 = std::max(0, static_cast<int>(std::floor(y)));
        int x1 = std::min(logical_w_, static_cast<int>(std::ceil(x + w)));
        int y1 = std::min(logical_h_, static_cast<int>(std::ceil(y + h)));
        float sa = a / 255.0f;
        float inv = 1.0f - sa;
        for (int py = y0; py < y1; ++py) {
            for (int px = x0; px < x1; ++px) {
                uint8_t* dp = &fb_[(static_cast<size_t>(py) * logical_w_ + px) * 4];
                dp[0] = static_cast<uint8_t>(r * sa + dp[0] * inv);
                dp[1] = static_cast<uint8_t>(g * sa + dp[1] * inv);
                dp[2] = static_cast<uint8_t>(b * sa + dp[2] * inv);
                dp[3] = 255;
            }
        }
        return;
    }
    if (sdl_renderer_) {
        SDL_SetRenderDrawBlendMode(sdl_renderer_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(sdl_renderer_, r, g, b, a);
        SDL_FRect rc{x, y, w, h};
        SDL_RenderFillRectF(sdl_renderer_, &rc);
    }
}

void Renderer::end_frame() {
    if (!headless_ && sdl_renderer_) {
        if (target_tex_) {
            SDL_SetRenderTarget(sdl_renderer_, nullptr);
            SDL_SetRenderDrawColor(sdl_renderer_, 0, 0, 0, 255);
            SDL_RenderClear(sdl_renderer_);
            SDL_Rect dst{present_x_, present_y_, present_w_, present_h_};
            SDL_RenderCopy(sdl_renderer_, target_tex_, nullptr, &dst);
        }
        if (frame_num_ <= 5) {
            platform::log_info("Renderer::end_frame #%u (cached textures=%u, vram=%.1f MB)",
                               static_cast<unsigned>(frame_num_),
                               static_cast<unsigned>(tex_cache_.size()),
                               vram_bytes_ / (1024.0 * 1024.0));
        }
        SDL_RenderPresent(sdl_renderer_);
    }
}

bool Renderer::dump_frame_bmp(const std::string& path) const {
    if (!headless_ || fb_.empty()) return false;
    // Write a standard 24-bit BMP
    int row_stride = ((logical_w_ * 3 + 3) / 4) * 4;
    uint32_t img_size = static_cast<uint32_t>(row_stride * logical_h_);
    uint32_t file_size = 54 + img_size;
    uint8_t header[54] = {0};
    header[0] = 'B'; header[1] = 'M';
    std::memcpy(&header[2], &file_size, 4);
    uint32_t off = 54; std::memcpy(&header[10], &off, 4);
    uint32_t dib = 40; std::memcpy(&header[14], &dib, 4);
    int32_t w = logical_w_, h = -logical_h_; // top-down
    std::memcpy(&header[18], &w, 4);
    std::memcpy(&header[22], &h, 4);
    uint16_t planes = 1, bpp = 24;
    std::memcpy(&header[26], &planes, 2);
    std::memcpy(&header[28], &bpp, 2);
    std::memcpy(&header[34], &img_size, 4);

    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(header), 54);
    std::vector<uint8_t> row(static_cast<size_t>(row_stride), 0);
    for (int y = 0; y < logical_h_; ++y) {
        for (int x = 0; x < logical_w_; ++x) {
            const uint8_t* p = &fb_[(static_cast<size_t>(y) * logical_w_ + x) * 4];
            row[x * 3 + 0] = p[2]; // B
            row[x * 3 + 1] = p[1]; // G
            row[x * 3 + 2] = p[0]; // R
        }
        f.write(reinterpret_cast<const char*>(row.data()), row_stride);
    }
    return f.good();
}
