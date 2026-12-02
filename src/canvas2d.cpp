#include "canvas2d.h"
#include "platform.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#ifdef USE_LIBPNG
#include <png.h>
#endif

namespace {

struct FontData {
    std::vector<uint8_t> ttf;
    stbtt_fontinfo info{};
    int ascent = 0;
    int descent = 0;
    int line_gap = 0;
    int ascii_adv[128] = {};
    bool loaded = false;
};

struct CachedGlyph {
    int adv = 0;
    int gw = 0;
    int gh = 0;
    int xoff = 0;
    int yoff = 0;
    std::vector<uint8_t> alpha;
};

FontData g_font;
std::unordered_map<uint64_t, CachedGlyph> g_glyph_cache;

inline uint64_t make_glyph_key(uint32_t cp, int size_q, int outline) {
    return (static_cast<uint64_t>(cp & 0xFFFFFFu) << 16) |
           (static_cast<uint64_t>(size_q & 0xFFFu) << 4) |
           static_cast<uint64_t>(outline & 0xFu);
}

const CachedGlyph& get_cached_glyph(uint32_t cp, float font_size, float scale, int outline) {
    int size_q = std::max(1, static_cast<int>(std::round(font_size * 2.0f)));
    int out_clamped = std::max(0, std::min(8, outline));
    uint64_t key = make_glyph_key(cp, size_q, out_clamped);
    auto it = g_glyph_cache.find(key);
    if (it != g_glyph_cache.end()) return it->second;

    if (g_glyph_cache.size() >= 2048) {
        g_glyph_cache.clear();
    }

    CachedGlyph g{};
    int lsb = 0;
    stbtt_GetCodepointHMetrics(&g_font.info, static_cast<int>(cp), &g.adv, &lsb);

    int gw = 0, gh = 0, xoff = 0, yoff = 0;
    unsigned char* bmp = stbtt_GetCodepointBitmap(&g_font.info, scale, scale,
                                                  static_cast<int>(cp), &gw, &gh, &xoff, &yoff);
    if (bmp && gw > 0 && gh > 0) {
        if (out_clamped == 0) {
            g.gw = gw;
            g.gh = gh;
            g.xoff = xoff;
            g.yoff = yoff;
            g.alpha.assign(bmp, bmp + static_cast<size_t>(gw) * static_cast<size_t>(gh));
        } else {
            int pad = out_clamped;
            int dw = gw + pad * 2;
            int dh = gh + pad * 2;
            g.gw = dw;
            g.gh = dh;
            g.xoff = xoff - pad;
            g.yoff = yoff - pad;
            g.alpha.assign(static_cast<size_t>(dw) * static_cast<size_t>(dh), 0);
            int r2 = pad * pad + 1;
            for (int gy = 0; gy < gh; ++gy) {
                for (int gx = 0; gx < gw; ++gx) {
                    uint8_t cov = bmp[gy * gw + gx];
                    if (cov == 0) continue;
                    int cy = gy + pad;
                    int cx = gx + pad;
                    for (int oy = -pad; oy <= pad; ++oy) {
                        uint8_t* dst_row = &g.alpha[static_cast<size_t>(cy + oy) * dw];
                        for (int ox = -pad; ox <= pad; ++ox) {
                            if (ox * ox + oy * oy <= r2) {
                                uint8_t& d = dst_row[cx + ox];
                                if (cov > d) d = cov;
                            }
                        }
                    }
                }
            }
        }
    }
    if (bmp) stbtt_FreeBitmap(bmp, nullptr);

    auto res = g_glyph_cache.emplace(key, std::move(g));
    return res.first->second;
}

uint32_t next_utf8(const std::string& s, size_t& i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) { ++i; return c; }
    if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
        uint32_t cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3F);
        i += 2;
        return cp;
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
        uint32_t cp = ((c & 0x0F) << 12) |
                      ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6) |
                      (static_cast<unsigned char>(s[i + 2]) & 0x3F);
        i += 3;
        return cp;
    }
    if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
        uint32_t cp = ((c & 0x07) << 18) |
                      ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12) |
                      ((static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6) |
                      (static_cast<unsigned char>(s[i + 3]) & 0x3F);
        i += 4;
        return cp;
    }
    ++i;
    return '?';
}

inline uint8_t clamp_u8(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

} // namespace

RGBA Gradient::sample(float t) const {
    if (stops.empty()) return {0, 0, 0, 0};
    if (t <= stops.front().offset) return stops.front().color;
    if (t >= stops.back().offset) return stops.back().color;
    for (size_t i = 0; i + 1 < stops.size(); ++i) {
        if (t >= stops[i].offset && t <= stops[i + 1].offset) {
            float span = stops[i + 1].offset - stops[i].offset;
            float f = span > 1e-6f ? (t - stops[i].offset) / span : 0.0f;
            const auto& a = stops[i].color;
            const auto& b = stops[i + 1].color;
            return {
                clamp_u8(static_cast<int>(a.r + (b.r - a.r) * f)),
                clamp_u8(static_cast<int>(a.g + (b.g - a.g) * f)),
                clamp_u8(static_cast<int>(a.b + (b.b - a.b) * f)),
                clamp_u8(static_cast<int>(a.a + (b.a - a.a) * f))
            };
        }
    }
    return stops.back().color;
}

bool Canvas2D::load_default_font(const std::string& ttf_path) {
    if (!platform::read_file_bytes(ttf_path, g_font.ttf)) {
        platform::log_error("Failed to read font: %s", ttf_path.c_str());
        return false;
    }
    int offset = stbtt_GetFontOffsetForIndex(g_font.ttf.data(), 0);
    if (!stbtt_InitFont(&g_font.info, g_font.ttf.data(), offset)) {
        platform::log_error("Failed to init stb_truetype font: %s", ttf_path.c_str());
        return false;
    }
    stbtt_GetFontVMetrics(&g_font.info, &g_font.ascent, &g_font.descent, &g_font.line_gap);
    for (int cp = 0; cp < 128; ++cp) {
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&g_font.info, cp, &adv, &lsb);
        g_font.ascii_adv[cp] = adv;
    }
    g_glyph_cache.clear();
    g_font.loaded = true;
    platform::log_info("Loaded font: %s", ttf_path.c_str());
    return true;
}

Canvas2D::Canvas2D(int w, int h) {
    resize(w, h);
}

void Canvas2D::mark_dirty(int x0, int y0, int x1, int y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > width_) x1 = width_;
    if (y1 > height_) y1 = height_;
    if (x0 >= x1 || y0 >= y1) return;
    if (!dirty_) {
        dirty_ = true;
        dirty_x0_ = x0; dirty_y0_ = y0;
        dirty_x1_ = x1; dirty_y1_ = y1;
    } else {
        if (x0 < dirty_x0_) dirty_x0_ = x0;
        if (y0 < dirty_y0_) dirty_y0_ = y0;
        if (x1 > dirty_x1_) dirty_x1_ = x1;
        if (y1 > dirty_y1_) dirty_y1_ = y1;
    }
    ++version_;
}

void Canvas2D::mark_all_dirty() {
    dirty_ = true;
    dirty_x0_ = 0; dirty_y0_ = 0;
    dirty_x1_ = width_; dirty_y1_ = height_;
    ++version_;
}

bool Canvas2D::consume_dirty_rect(int& x, int& y, int& w, int& h) const {
    if (!dirty_ || dirty_x0_ >= dirty_x1_ || dirty_y0_ >= dirty_y1_) {
        dirty_ = false;
        return false;
    }
    x = dirty_x0_;
    y = dirty_y0_;
    w = dirty_x1_ - dirty_x0_;
    h = dirty_y1_ - dirty_y0_;
    dirty_ = false;
    return true;
}

void Canvas2D::resize(int w, int h) {
    width_ = std::max(0, w);
    height_ = std::max(0, h);
    phys_width_ = width_;
    phys_height_ = height_;
    half_res_ = false;
    format_ = PixelFormat::RGBA8888;
    source_path_.clear();
    // Lazy allocation: newly created or resized canvases start with 0 bytes allocated!
    // Backing memory is only allocated on the first actual drawing operation.
    pixels_.clear();
    pixels_.shrink_to_fit();
    mark_all_dirty();
}

bool Canvas2D::ensure_pixels_allocated() {
    if (!pixels_.empty()) {
        if (format_ != PixelFormat::RGBA8888 || half_res_) {
            ensure_rgba8888();
        }
        return !pixels_.empty();
    }
    if (!source_path_.empty()) {
        if (ensure_pixels_loaded()) {
            source_path_.clear(); // Becoming mutable
            ensure_rgba8888();
            return !pixels_.empty();
        }
    }
    if (width_ <= 0 || height_ <= 0) return false;
    phys_width_ = width_;
    phys_height_ = height_;
    half_res_ = false;
    format_ = PixelFormat::RGBA8888;
    pixels_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4, 0);
    return true;
}

void Canvas2D::unload_cpu_pixels() const {
    if (!source_path_.empty() && !pixels_.empty()) {
        pixels_.clear();
        pixels_.shrink_to_fit();
    }
}

RGBA Canvas2D::read_pixel(int phys_x, int phys_y) const {
    if (pixels_.empty()) return {0, 0, 0, 0};
    size_t idx = static_cast<size_t>(phys_y) * static_cast<size_t>(phys_width_) + static_cast<size_t>(phys_x);
    if (format_ == PixelFormat::RGBA8888) {
        const uint8_t* p = &pixels_[idx * 4];
        return {p[0], p[1], p[2], p[3]};
    }
    uint16_t v = 0;
    std::memcpy(&v, &pixels_[idx * 2], 2);
    if (format_ == PixelFormat::RGB565) {
        uint8_t r5 = static_cast<uint8_t>((v >> 11) & 0x1F);
        uint8_t g6 = static_cast<uint8_t>((v >> 5) & 0x3F);
        uint8_t b5 = static_cast<uint8_t>(v & 0x1F);
        return {
            static_cast<uint8_t>((r5 << 3) | (r5 >> 2)),
            static_cast<uint8_t>((g6 << 2) | (g6 >> 4)),
            static_cast<uint8_t>((b5 << 3) | (b5 >> 2)),
            255
        };
    } else {
        uint8_t r4 = static_cast<uint8_t>((v >> 12) & 0x0F);
        uint8_t g4 = static_cast<uint8_t>((v >> 8) & 0x0F);
        uint8_t b4 = static_cast<uint8_t>((v >> 4) & 0x0F);
        uint8_t a4 = static_cast<uint8_t>(v & 0x0F);
        return {
            static_cast<uint8_t>((r4 << 4) | r4),
            static_cast<uint8_t>((g4 << 4) | g4),
            static_cast<uint8_t>((b4 << 4) | b4),
            static_cast<uint8_t>((a4 << 4) | a4)
        };
    }
}

void Canvas2D::ensure_rgba8888() {
    if (!pixels_.empty() && format_ == PixelFormat::RGBA8888 && !half_res_) return;
    if (pixels_.empty() && !source_path_.empty()) {
        ensure_pixels_loaded();
    }
    source_path_.clear(); // Becoming mutable
    std::vector<uint8_t> rgba(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4, 0);
    if (!pixels_.empty() && phys_width_ > 0 && phys_height_ > 0) {
        for (int y = 0; y < height_; ++y) {
            int py = half_res_ ? std::min(phys_height_ - 1, y >> 1) : y;
            for (int x = 0; x < width_; ++x) {
                int px = half_res_ ? std::min(phys_width_ - 1, x >> 1) : x;
                RGBA c = read_pixel(px, py);
                uint8_t* dp = &rgba[(static_cast<size_t>(y) * width_ + x) * 4];
                dp[0] = c.r; dp[1] = c.g; dp[2] = c.b; dp[3] = c.a;
            }
        }
    }
    pixels_.swap(rgba);
    phys_width_ = width_;
    phys_height_ = height_;
    half_res_ = false;
    format_ = PixelFormat::RGBA8888;
}

#ifdef USE_LIBPNG
namespace {
struct PngMemReader {
    const uint8_t* data;
    size_t size;
    size_t pos;
};

void png_read_mem(png_structp png_ptr, png_bytep out, png_size_t len) {
    auto* r = static_cast<PngMemReader*>(png_get_io_ptr(png_ptr));
    if (r->pos + len > r->size) {
        png_error(png_ptr, "EOF in PNG memory stream");
        return;
    }
    std::memcpy(out, r->data + r->pos, len);
    r->pos += len;
}

bool decode_png_libpng(const uint8_t* data, size_t size, int& out_w, int& out_h, std::vector<uint8_t>& out_rgba) {
    if (size < 8 || png_sig_cmp(data, 0, 8) != 0) return false;

    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) return false;
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_read_struct(&png, nullptr, nullptr);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, nullptr);
        return false;
    }

    PngMemReader reader{data, size, 0};
    png_set_read_fn(png, &reader, png_read_mem);
    png_read_info(png, info);

    png_uint_32 w = png_get_image_width(png, info);
    png_uint_32 h = png_get_image_height(png, info);
    png_byte color_type = png_get_color_type(png, info);
    png_byte bit_depth = png_get_bit_depth(png, info);

    if (bit_depth == 16) png_set_strip_16(png);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }

    png_read_update_info(png, info);

    out_w = static_cast<int>(w);
    out_h = static_cast<int>(h);
    out_rgba.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    std::vector<png_bytep> rows(h);
    for (png_uint_32 y = 0; y < h; ++y) {
        rows[y] = out_rgba.data() + static_cast<size_t>(y) * w * 4;
    }
    png_read_image(png, rows.data());
    png_destroy_read_struct(&png, &info, nullptr);
    return true;
}
} // namespace
#endif

namespace {

// Minimal, zero-dependency LZ4 raw block decompressor (~200-350 MB/s on Vita ARMv7)
bool lz4_decompress_block(const uint8_t* src, size_t src_size, uint8_t* dst, size_t dst_size) {
    size_t ip = 0;
    size_t op = 0;
    while (ip < src_size) {
        uint8_t tok = src[ip++];
        size_t lit_len = tok >> 4;
        if (lit_len == 15) {
            uint8_t s;
            do {
                if (ip >= src_size) return false;
                s = src[ip++];
                lit_len += s;
            } while (s == 255);
        }
        if (ip + lit_len > src_size || op + lit_len > dst_size) return false;
        if (lit_len > 0) {
            std::memcpy(dst + op, src + ip, lit_len);
            ip += lit_len;
            op += lit_len;
        }
        if (ip >= src_size) break; // End of LZ4 block

        if (ip + 2 > src_size) return false;
        size_t offset = static_cast<size_t>(src[ip]) | (static_cast<size_t>(src[ip + 1]) << 8);
        ip += 2;
        if (offset == 0 || offset > op) return false;

        size_t match_len = (tok & 0x0F) + 4;
        if ((tok & 0x0F) == 15) {
            uint8_t s;
            do {
                if (ip >= src_size) return false;
                s = src[ip++];
                match_len += s;
            } while (s == 255);
        }
        if (op + match_len > dst_size) return false;

        size_t match_pos = op - offset;
        if (offset >= match_len) {
            std::memcpy(dst + op, dst + match_pos, match_len);
            op += match_len;
        } else {
            // Overlapping match (RLE-like pattern)
            for (size_t i = 0; i < match_len; ++i) {
                dst[op + i] = dst[match_pos + i];
            }
            op += match_len;
        }
    }
    return op == dst_size;
}

bool decode_mvtex(const uint8_t* data, size_t size, int& out_w, int& out_h, std::vector<uint8_t>& out_rgba) {
    if (size < 16 || std::memcmp(data, "MVTX", 4) != 0) return false;
    uint32_t w = 0, h = 0, comp_size = 0;
    std::memcpy(&w, data + 4, 4);
    std::memcpy(&h, data + 8, 4);
    std::memcpy(&comp_size, data + 12, 4);
    if (w == 0 || h == 0 || w > 8192 || h > 8192 || 16u + comp_size > size) return false;

    size_t raw_size = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
    out_rgba.resize(raw_size);
    if (!lz4_decompress_block(data + 16, comp_size, out_rgba.data(), raw_size)) {
        out_rgba.clear();
        return false;
    }
    out_w = static_cast<int>(w);
    out_h = static_cast<int>(h);
    return true;
}

// MVT2: 20-byte header <4sIIII (magic, phys_w, phys_h, flags, comp_size)
// flags: low byte 1=RGB565, 2=RGBA4444; bit 0x100 = half_res (logical = 2x physical)
bool decode_mvtex2(const uint8_t* data, size_t size,
                   int& out_log_w, int& out_log_h,
                   int& out_phys_w, int& out_phys_h,
                   PixelFormat& out_fmt, bool& out_half_res,
                   std::vector<uint8_t>& out_pixels) {
    if (size < 20 || std::memcmp(data, "MVT2", 4) != 0) return false;
    uint32_t phys_w = 0, phys_h = 0, flags = 0, comp_size = 0;
    std::memcpy(&phys_w, data + 4, 4);
    std::memcpy(&phys_h, data + 8, 4);
    std::memcpy(&flags, data + 12, 4);
    std::memcpy(&comp_size, data + 16, 4);
    if (phys_w == 0 || phys_h == 0 || phys_w > 8192 || phys_h > 8192 || 20u + comp_size > size) return false;

    uint32_t fmt_code = flags & 0xFF;
    bool half_res = (flags & 0x100) != 0;
    PixelFormat fmt = PixelFormat::RGBA8888;
    size_t bpp = 4;
    if (fmt_code == 1) { fmt = PixelFormat::RGB565; bpp = 2; }
    else if (fmt_code == 2) { fmt = PixelFormat::RGBA4444; bpp = 2; }

    size_t raw_size = static_cast<size_t>(phys_w) * static_cast<size_t>(phys_h) * bpp;
    out_pixels.resize(raw_size);
    if (!lz4_decompress_block(data + 20, comp_size, out_pixels.data(), raw_size)) {
        out_pixels.clear();
        return false;
    }
    out_phys_w = static_cast<int>(phys_w);
    out_phys_h = static_cast<int>(phys_h);
    out_log_w = half_res ? out_phys_w * 2 : out_phys_w;
    out_log_h = half_res ? out_phys_h * 2 : out_phys_h;
    out_fmt = fmt;
    out_half_res = half_res;
    return true;
}

} // namespace

bool Canvas2D::load_from_image_file(const std::string& full_path) {
    source_path_ = full_path;
    pixels_.clear();
    if (!ensure_pixels_loaded()) {
        source_path_.clear();
        return false;
    }
    mark_all_dirty();
    return true;
}

bool Canvas2D::ensure_pixels_loaded() const {
    if (!pixels_.empty()) return true;
    if (source_path_.empty()) return false;

    const std::string& full_path = source_path_;
    std::vector<uint8_t> bytes;
    // Fast path: try pre-decoded LZ4 .mvtex texture first (~30x faster than libpng on Vita)
    if (full_path.size() > 4 &&
        (full_path.compare(full_path.size() - 4, 4, ".png") == 0 ||
         full_path.compare(full_path.size() - 4, 4, ".PNG") == 0)) {
        std::string mvtex_path = full_path.substr(0, full_path.size() - 4) + ".mvtex";
        if (platform::read_file_bytes(mvtex_path, bytes)) {
            int lw = 0, lh = 0, pw = 0, ph = 0;
            PixelFormat fmt = PixelFormat::RGBA8888;
            bool hres = false;
            if (decode_mvtex2(bytes.data(), bytes.size(), lw, lh, pw, ph, fmt, hres, pixels_)) {
                const_cast<Canvas2D*>(this)->width_ = lw;
                const_cast<Canvas2D*>(this)->height_ = lh;
                phys_width_ = pw;
                phys_height_ = ph;
                format_ = fmt;
                half_res_ = hres;
                return true;
            }
            int fw = 0, fh = 0;
            if (decode_mvtex(bytes.data(), bytes.size(), fw, fh, pixels_)) {
                const_cast<Canvas2D*>(this)->width_ = fw;
                const_cast<Canvas2D*>(this)->height_ = fh;
                phys_width_ = fw;
                phys_height_ = fh;
                format_ = PixelFormat::RGBA8888;
                half_res_ = false;
                return true;
            }
            bytes.clear();
        }
    }

    if (!platform::read_file_bytes(full_path, bytes)) {
        return false;
    }
    // Also handle .mvtex directly if requested
    if (bytes.size() >= 16) {
        int lw = 0, lh = 0, pw = 0, ph = 0;
        PixelFormat fmt = PixelFormat::RGBA8888;
        bool hres = false;
        if (decode_mvtex2(bytes.data(), bytes.size(), lw, lh, pw, ph, fmt, hres, pixels_)) {
            const_cast<Canvas2D*>(this)->width_ = lw;
            const_cast<Canvas2D*>(this)->height_ = lh;
            phys_width_ = pw;
            phys_height_ = ph;
            format_ = fmt;
            half_res_ = hres;
            return true;
        }
        int fw = 0, fh = 0;
        if (decode_mvtex(bytes.data(), bytes.size(), fw, fh, pixels_)) {
            const_cast<Canvas2D*>(this)->width_ = fw;
            const_cast<Canvas2D*>(this)->height_ = fh;
            phys_width_ = fw;
            phys_height_ = fh;
            format_ = PixelFormat::RGBA8888;
            half_res_ = false;
            return true;
        }
    }
#ifdef USE_LIBPNG
    int pw = 0, ph = 0;
    if (decode_png_libpng(bytes.data(), bytes.size(), pw, ph, pixels_)) {
        const_cast<Canvas2D*>(this)->width_ = pw;
        const_cast<Canvas2D*>(this)->height_ = ph;
        phys_width_ = pw;
        phys_height_ = ph;
        format_ = PixelFormat::RGBA8888;
        half_res_ = false;
        return true;
    }
#endif
    int w = 0, h = 0, ch = 0;
    unsigned char* img = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &ch, 4);
    if (!img) {
        platform::log_error("stbi_load failed for %s: %s", full_path.c_str(), stbi_failure_reason());
        return false;
    }
    const_cast<Canvas2D*>(this)->width_ = w;
    const_cast<Canvas2D*>(this)->height_ = h;
    phys_width_ = w;
    phys_height_ = h;
    format_ = PixelFormat::RGBA8888;
    half_res_ = false;
    pixels_.assign(img, img + static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    stbi_image_free(img);
    return true;
}

void Canvas2D::save() {
    stack_.push_back(state_);
}

void Canvas2D::restore() {
    if (!stack_.empty()) {
        state_ = stack_.back();
        stack_.pop_back();
    }
}

RGBA Canvas2D::parse_css_color(const std::string& raw) {
    std::string s;
    for (char c : raw) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    if (s.empty() || s == "transparent") return {0, 0, 0, 0};
    if (s == "black") return {0, 0, 0, 255};
    if (s == "white") return {255, 255, 255, 255};
    if (s == "red") return {255, 0, 0, 255};
    if (s == "green") return {0, 128, 0, 255};
    if (s == "blue") return {0, 0, 255, 255};
    if (s == "yellow") return {255, 255, 0, 255};

    if (s[0] == '#') {
        unsigned int val = 0;
        if (s.size() == 4) {
            int r = std::strtol(s.substr(1, 1).c_str(), nullptr, 16) * 17;
            int g = std::strtol(s.substr(2, 1).c_str(), nullptr, 16) * 17;
            int b = std::strtol(s.substr(3, 1).c_str(), nullptr, 16) * 17;
            return {clamp_u8(r), clamp_u8(g), clamp_u8(b), 255};
        } else if (s.size() == 7) {
            std::sscanf(s.c_str() + 1, "%x", &val);
            return {
                static_cast<uint8_t>((val >> 16) & 0xFF),
                static_cast<uint8_t>((val >> 8) & 0xFF),
                static_cast<uint8_t>(val & 0xFF),
                255
            };
        } else if (s.size() == 9) {
            std::sscanf(s.c_str() + 1, "%x", &val);
            return {
                static_cast<uint8_t>((val >> 24) & 0xFF),
                static_cast<uint8_t>((val >> 16) & 0xFF),
                static_cast<uint8_t>((val >> 8) & 0xFF),
                static_cast<uint8_t>(val & 0xFF)
            };
        }
    }
    if (s.rfind("rgba(", 0) == 0) {
        int r = 0, g = 0, b = 0;
        float a = 1.0f;
        if (std::sscanf(s.c_str(), "rgba(%d,%d,%d,%f)", &r, &g, &b, &a) == 4) {
            return {clamp_u8(r), clamp_u8(g), clamp_u8(b), clamp_u8(static_cast<int>(a * 255.0f + 0.5f))};
        }
    }
    if (s.rfind("rgb(", 0) == 0) {
        int r = 0, g = 0, b = 0;
        if (std::sscanf(s.c_str(), "rgb(%d,%d,%d)", &r, &g, &b) == 3) {
            return {clamp_u8(r), clamp_u8(g), clamp_u8(b), 255};
        }
    }
    return {255, 255, 255, 255};
}

void Canvas2D::set_fill_color(const std::string& css) {
    state_.use_fill_gradient = false;
    state_.fill_color = parse_css_color(css);
}

void Canvas2D::set_fill_gradient(const Gradient& g) {
    state_.use_fill_gradient = true;
    state_.fill_gradient = g;
}

void Canvas2D::set_stroke_color(const std::string& css) {
    state_.stroke_color = parse_css_color(css);
}

void Canvas2D::set_global_alpha(float a) {
    state_.global_alpha = std::max(0.0f, std::min(1.0f, a));
}

void Canvas2D::set_line_width(float w) {
    state_.line_width = std::max(0.5f, w);
}

void Canvas2D::set_font(const std::string& css_font) {
    // Parse "<size>px" from CSS font string like "28px GameFont" or "italic 24px GameFont"
    size_t px = css_font.find("px");
    if (px != std::string::npos) {
        size_t start = px;
        while (start > 0 && (std::isdigit(static_cast<unsigned char>(css_font[start - 1])) || css_font[start - 1] == '.')) {
            --start;
        }
        float sz = std::strtof(css_font.substr(start, px - start).c_str(), nullptr);
        if (sz > 1.0f && sz < 256.0f) state_.font_size = sz;
    }
}

void Canvas2D::set_text_align(const std::string& align) { state_.text_align = align; }
void Canvas2D::set_text_baseline(const std::string& baseline) { state_.text_baseline = baseline; }

void Canvas2D::set_composite(const std::string& op) {
    if (op == "copy") state_.composite = CompositeOp::Copy;
    else if (op == "destination-out") state_.composite = CompositeOp::DestinationOut;
    else if (op == "source-atop") state_.composite = CompositeOp::SourceAtop;
    else if (op == "lighter") state_.composite = CompositeOp::Lighter;
    else if (op == "multiply") state_.composite = CompositeOp::Multiply;
    else if (op == "screen") state_.composite = CompositeOp::Screen;
    else state_.composite = CompositeOp::SourceOver;
}

void Canvas2D::set_clip_rect(int x, int y, int w, int h) {
    state_.has_clip = true;
    state_.clip_x = x;
    state_.clip_y = y;
    state_.clip_w = w;
    state_.clip_h = h;
}

void Canvas2D::blend_pixel(int x, int y, RGBA src) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
    if (state_.has_clip) {
        if (x < state_.clip_x || y < state_.clip_y ||
            x >= state_.clip_x + state_.clip_w || y >= state_.clip_y + state_.clip_h) {
            return;
        }
    }
    uint8_t* dst = &pixels_[(static_cast<size_t>(y) * width_ + x) * 4];
    float sa = (src.a / 255.0f) * state_.global_alpha;

    switch (state_.composite) {
        case CompositeOp::Copy: {
            dst[0] = src.r;
            dst[1] = src.g;
            dst[2] = src.b;
            dst[3] = clamp_u8(static_cast<int>(sa * 255.0f + 0.5f));
            return;
        }
        case CompositeOp::DestinationOut: {
            float keep = 1.0f - sa;
            dst[3] = clamp_u8(static_cast<int>(dst[3] * keep + 0.5f));
            return;
        }
        case CompositeOp::Lighter: {
            if (sa <= 0.0f) return;
            dst[0] = clamp_u8(static_cast<int>(dst[0] + src.r * sa));
            dst[1] = clamp_u8(static_cast<int>(dst[1] + src.g * sa));
            dst[2] = clamp_u8(static_cast<int>(dst[2] + src.b * sa));
            dst[3] = clamp_u8(static_cast<int>(dst[3] + 255.0f * sa));
            return;
        }
        case CompositeOp::SourceAtop: {
            if (dst[3] == 0 || sa <= 0.0f) return;
            float inv = 1.0f - sa;
            dst[0] = clamp_u8(static_cast<int>(src.r * sa + dst[0] * inv));
            dst[1] = clamp_u8(static_cast<int>(src.g * sa + dst[1] * inv));
            dst[2] = clamp_u8(static_cast<int>(src.b * sa + dst[2] * inv));
            return;
        }
        case CompositeOp::Multiply: {
            if (sa <= 0.0f) return;
            float mr = (dst[0] * src.r) / 255.0f;
            float mg = (dst[1] * src.g) / 255.0f;
            float mb = (dst[2] * src.b) / 255.0f;
            float inv = 1.0f - sa;
            dst[0] = clamp_u8(static_cast<int>(mr * sa + dst[0] * inv));
            dst[1] = clamp_u8(static_cast<int>(mg * sa + dst[1] * inv));
            dst[2] = clamp_u8(static_cast<int>(mb * sa + dst[2] * inv));
            return;
        }
        case CompositeOp::Screen: {
            if (sa <= 0.0f) return;
            float sr = 255.0f - ((255.0f - dst[0]) * (255.0f - src.r)) / 255.0f;
            float sg = 255.0f - ((255.0f - dst[1]) * (255.0f - src.g)) / 255.0f;
            float sb = 255.0f - ((255.0f - dst[2]) * (255.0f - src.b)) / 255.0f;
            float inv = 1.0f - sa;
            dst[0] = clamp_u8(static_cast<int>(sr * sa + dst[0] * inv));
            dst[1] = clamp_u8(static_cast<int>(sg * sa + dst[1] * inv));
            dst[2] = clamp_u8(static_cast<int>(sb * sa + dst[2] * inv));
            return;
        }
        case CompositeOp::SourceOver:
        default: {
            if (sa <= 0.0f) return;
            if (sa >= 0.999f) {
                dst[0] = src.r;
                dst[1] = src.g;
                dst[2] = src.b;
                dst[3] = 255;
                return;
            }
            float da = dst[3] / 255.0f;
            float out_a = sa + da * (1.0f - sa);
            if (out_a <= 1e-6f) {
                dst[0] = dst[1] = dst[2] = dst[3] = 0;
                return;
            }
            float inv = (1.0f - sa) * da;
            dst[0] = clamp_u8(static_cast<int>((src.r * sa + dst[0] * inv) / out_a + 0.5f));
            dst[1] = clamp_u8(static_cast<int>((src.g * sa + dst[1] * inv) / out_a + 0.5f));
            dst[2] = clamp_u8(static_cast<int>((src.b * sa + dst[2] * inv) / out_a + 0.5f));
            dst[3] = clamp_u8(static_cast<int>(out_a * 255.0f + 0.5f));
            return;
        }
    }
}

void Canvas2D::clear_rect(float x, float y, float w, float h) {
    int x0 = std::max(0, static_cast<int>(std::floor(x)));
    int y0 = std::max(0, static_cast<int>(std::floor(y)));
    int x1 = std::min(width_, static_cast<int>(std::ceil(x + w)));
    int y1 = std::min(height_, static_cast<int>(std::ceil(y + h)));
    if (x0 >= x1 || y0 >= y1) return;

    // If the canvas is already empty/unallocated and not file-backed, clearing is a no-op!
    if (pixels_.empty() && source_path_.empty()) {
        return;
    }
    // If clearing the entire canvas, free the CPU buffer back to 0 bytes!
    if (x0 <= 0 && y0 <= 0 && x1 >= width_ && y1 >= height_) {
        source_path_.clear();
        pixels_.clear();
        pixels_.shrink_to_fit();
        mark_all_dirty();
        return;
    }
    if (!ensure_pixels_allocated()) return;
    for (int py = y0; py < y1; ++py) {
        if (x1 > x0) {
            std::memset(&pixels_[(static_cast<size_t>(py) * width_ + x0) * 4], 0, static_cast<size_t>(x1 - x0) * 4);
        }
    }
    mark_dirty(x0, y0, x1, y1);
}

void Canvas2D::fill_rect(float x, float y, float w, float h) {
    int x0 = std::max(0, static_cast<int>(std::floor(x)));
    int y0 = std::max(0, static_cast<int>(std::floor(y)));
    int x1 = std::min(width_, static_cast<int>(std::ceil(x + w)));
    int y1 = std::min(height_, static_cast<int>(std::ceil(y + h)));
    if (x0 >= x1 || y0 >= y1) return;
    if (!ensure_pixels_allocated()) return;

    if (!state_.use_fill_gradient) {
        // Fast path: opaque solid fill without clip
        if (!state_.has_clip &&
            (state_.composite == CompositeOp::Copy ||
             (state_.composite == CompositeOp::SourceOver && state_.fill_color.a == 255 && state_.global_alpha >= 0.999f))) {
            uint8_t a8 = (state_.composite == CompositeOp::Copy)
                ? clamp_u8(static_cast<int>(state_.fill_color.a * state_.global_alpha + 0.5f))
                : 255;
            uint8_t px4[4] = {state_.fill_color.r, state_.fill_color.g, state_.fill_color.b, a8};
            uint32_t packed = 0;
            std::memcpy(&packed, px4, 4);
            for (int py = y0; py < y1; ++py) {
                uint32_t* row = reinterpret_cast<uint32_t*>(&pixels_[(static_cast<size_t>(py) * width_ + x0) * 4]);
                for (int n = 0; n < x1 - x0; ++n) row[n] = packed;
            }
        } else {
            for (int py = y0; py < y1; ++py) {
                for (int px = x0; px < x1; ++px) {
                    blend_pixel(px, py, state_.fill_color);
                }
            }
        }
    } else {
        const auto& g = state_.fill_gradient;
        float dx = g.x1 - g.x0;
        float dy = g.y1 - g.y0;
        float len2 = dx * dx + dy * dy;
        for (int py = y0; py < y1; ++py) {
            for (int px = x0; px < x1; ++px) {
                float t = 0.0f;
                if (g.is_radial) {
                    float dist = std::hypot(px - g.x1, py - g.y1);
                    float span = g.r1 - g.r0;
                    t = span > 1e-6f ? (dist - g.r0) / span : 1.0f;
                } else if (len2 > 1e-6f) {
                    t = ((px - g.x0) * dx + (py - g.y0) * dy) / len2;
                }
                t = std::max(0.0f, std::min(1.0f, t));
                blend_pixel(px, py, g.sample(t));
            }
        }
    }
    mark_dirty(x0, y0, x1, y1);
}

void Canvas2D::stroke_rect(float x, float y, float w, float h) {
    float lw = std::max(1.0f, state_.line_width);
    RGBA saved = state_.fill_color;
    bool saved_grad = state_.use_fill_gradient;
    state_.use_fill_gradient = false;
    state_.fill_color = state_.stroke_color;
    fill_rect(x, y, w, lw);
    fill_rect(x, y + h - lw, w, lw);
    fill_rect(x, y, lw, h);
    fill_rect(x + w - lw, y, lw, h);
    state_.fill_color = saved;
    state_.use_fill_gradient = saved_grad;
}

void Canvas2D::fill_circle(float cx, float cy, float radius) {
    if (radius <= 0.0f) return;
    int x0 = std::max(0, static_cast<int>(std::floor(cx - radius)));
    int y0 = std::max(0, static_cast<int>(std::floor(cy - radius)));
    int x1 = std::min(width_, static_cast<int>(std::ceil(cx + radius)));
    int y1 = std::min(height_, static_cast<int>(std::ceil(cy + radius)));
    if (x0 >= x1 || y0 >= y1) return;
    if (!ensure_pixels_allocated()) return;
    float r2 = radius * radius;
    const auto& g = state_.fill_gradient;

    // Precompute a 256-entry gradient LUT when using radial gradient (eliminates per-pixel stop search)
    RGBA lut[256];
    float inv_span = 0.0f;
    if (state_.use_fill_gradient) {
        float span = g.r1 - g.r0;
        inv_span = span > 1e-6f ? (255.0f / span) : 0.0f;
        for (int i = 0; i < 256; ++i) {
            lut[i] = g.sample(i / 255.0f);
        }
    }

    for (int py = y0; py < y1; ++py) {
        float dy = py + 0.5f - cy;
        float dy2 = dy * dy;
        for (int px = x0; px < x1; ++px) {
            float dx = px + 0.5f - cx;
            float d2 = dx * dx + dy2;
            if (d2 <= r2) {
                RGBA c = state_.fill_color;
                if (state_.use_fill_gradient) {
                    int idx = static_cast<int>((std::sqrt(d2) - g.r0) * inv_span);
                    if (idx < 0) idx = 0;
                    else if (idx > 255) idx = 255;
                    c = lut[idx];
                }
                blend_pixel(px, py, c);
            }
        }
    }
    mark_dirty(x0, y0, x1, y1);
}

void Canvas2D::draw_image(const Canvas2D& src,
                          float sx, float sy, float sw, float sh,
                          float dx, float dy, float dw, float dh) {
    if (src.width_ <= 0 || src.height_ <= 0 || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    if (src.is_empty_transparent()) return;
    if (!src.ensure_pixels_loaded()) return;

    int x0 = std::max(0, static_cast<int>(std::floor(dx)));
    int y0 = std::max(0, static_cast<int>(std::floor(dy)));
    int x1 = std::min(width_, static_cast<int>(std::ceil(dx + dw)));
    int y1 = std::min(height_, static_cast<int>(std::ceil(dy + dh)));
    if (x0 >= x1 || y0 >= y1) return;
    if (!ensure_pixels_allocated()) return;

    // Fast integer path for 1:1 unclipped SourceOver / Copy blits when src is RGBA8888 full-res
    bool is_1to1 = (std::abs(sw - dw) < 0.01f && std::abs(sh - dh) < 0.01f);
    if (src.format_ == PixelFormat::RGBA8888 && !src.half_res_ &&
        is_1to1 && !state_.has_clip && state_.global_alpha >= 0.999f &&
        (state_.composite == CompositeOp::SourceOver || state_.composite == CompositeOp::Copy)) {
        int off_x = static_cast<int>(std::floor(sx)) - static_cast<int>(std::floor(dx));
        int off_y = static_cast<int>(std::floor(sy)) - static_cast<int>(std::floor(dy));
        int rx0 = std::max(x0, -off_x);
        int ry0 = std::max(y0, -off_y);
        int rx1 = std::min(x1, src.width_ - off_x);
        int ry1 = std::min(y1, src.height_ - off_y);
        if (rx0 < rx1 && ry0 < ry1) {
            int span = rx1 - rx0;
            if (state_.composite == CompositeOp::Copy) {
                for (int py = ry0; py < ry1; ++py) {
                    const uint8_t* sp = &src.pixels_[(static_cast<size_t>(py + off_y) * src.width_ + (rx0 + off_x)) * 4];
                    uint8_t* dp = &pixels_[(static_cast<size_t>(py) * width_ + rx0) * 4];
                    std::memcpy(dp, sp, static_cast<size_t>(span) * 4);
                }
            } else {
                for (int py = ry0; py < ry1; ++py) {
                    const uint8_t* sp = &src.pixels_[(static_cast<size_t>(py + off_y) * src.width_ + (rx0 + off_x)) * 4];
                    uint8_t* dp = &pixels_[(static_cast<size_t>(py) * width_ + rx0) * 4];
                    for (int n = 0; n < span; ++n, sp += 4, dp += 4) {
                        uint32_t sa = sp[3];
                        if (sa == 0) continue;
                        if (sa == 255) {
                            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
                        } else {
                            uint32_t inv = 255 - sa;
                            uint32_t out_a = sa + ((dp[3] * inv) >> 8);
                            dp[0] = static_cast<uint8_t>((sp[0] * sa + dp[0] * inv) >> 8);
                            dp[1] = static_cast<uint8_t>((sp[1] * sa + dp[1] * inv) >> 8);
                            dp[2] = static_cast<uint8_t>((sp[2] * sa + dp[2] * inv) >> 8);
                            dp[3] = static_cast<uint8_t>(out_a > 255 ? 255 : out_a);
                        }
                    }
                }
            }
            mark_dirty(rx0, ry0, rx1, ry1);
            return;
        }
    }

    float scale_x = sw / dw;
    float scale_y = sh / dh;

    // Fast 16.16 fixed-point integer scaled blit for RGBA8888 full-res (Window._refreshBack / _refreshFrame)
    if (src.format_ == PixelFormat::RGBA8888 && !src.half_res_ &&
        !state_.has_clip && state_.global_alpha >= 0.999f &&
        (state_.composite == CompositeOp::SourceOver || state_.composite == CompositeOp::Copy)) {
        const int32_t step_x = static_cast<int32_t>(scale_x * 65536.0f);
        const int32_t start_ux = static_cast<int32_t>((sx + (x0 - dx) * scale_x) * 65536.0f);
        const int src_w = src.width_;
        const int src_h = src.height_;
        const bool is_copy = (state_.composite == CompositeOp::Copy);
        const uint8_t* src_base = src.pixels_.data();

        // Clamp horizontal destination range so inner loop needs zero bounds checks
        int rx0 = x0;
        int rx1 = x1;
        while (rx0 < rx1) {
            int sx_i = (start_ux + (rx0 - x0) * step_x) >> 16;
            if (sx_i >= 0 && sx_i < src_w) break;
            ++rx0;
        }
        while (rx1 > rx0) {
            int sx_i = (start_ux + (rx1 - 1 - x0) * step_x) >> 16;
            if (sx_i >= 0 && sx_i < src_w) break;
            --rx1;
        }

        if (rx0 < rx1) {
            const int span = rx1 - rx0;
            const int32_t row_ux0 = start_ux + (rx0 - x0) * step_x;
            for (int py = y0; py < y1; ++py) {
                int src_y = static_cast<int>(std::floor(sy + (py - dy) * scale_y));
                if (src_y < 0 || src_y >= src_h) continue;
                const uint32_t* srow = reinterpret_cast<const uint32_t*>(src_base + static_cast<size_t>(src_y) * src_w * 4);
                uint32_t* drow = reinterpret_cast<uint32_t*>(&pixels_[(static_cast<size_t>(py) * width_ + rx0) * 4]);
                int32_t ux = row_ux0;
                if (is_copy) {
                    for (int n = 0; n < span; ++n, ux += step_x) {
                        drow[n] = srow[ux >> 16];
                    }
                } else {
                    for (int n = 0; n < span; ++n, ux += step_x) {
                        uint32_t spx = srow[ux >> 16];
                        uint32_t sa = spx >> 24;
                        if (sa == 0) continue;
                        if (sa == 255) {
                            drow[n] = spx;
                        } else {
                            uint32_t dpx = drow[n];
                            if ((dpx >> 24) == 0) {
                                drow[n] = spx;
                            } else {
                                uint32_t inv = 255 - sa;
                                uint32_t sr = spx & 0xFF;
                                uint32_t sg = (spx >> 8) & 0xFF;
                                uint32_t sb = (spx >> 16) & 0xFF;
                                uint32_t dr = dpx & 0xFF;
                                uint32_t dg = (dpx >> 8) & 0xFF;
                                uint32_t db = (dpx >> 16) & 0xFF;
                                uint32_t da = dpx >> 24;
                                uint32_t or_ = (sr * sa + dr * inv) >> 8;
                                uint32_t og_ = (sg * sa + dg * inv) >> 8;
                                uint32_t ob_ = (sb * sa + db * inv) >> 8;
                                uint32_t oa_ = sa + ((da * inv) >> 8);
                                if (oa_ > 255) oa_ = 255;
                                drow[n] = or_ | (og_ << 8) | (ob_ << 16) | (oa_ << 24);
                            }
                        }
                    }
                }
            }
            mark_dirty(rx0, y0, rx1, y1);
            return;
        }
    }

    for (int py = y0; py < y1; ++py) {
        int src_y = static_cast<int>(std::floor(sy + (py - dy) * scale_y));
        if (src_y < 0 || src_y >= src.height_) continue;
        int phys_y = src.half_res_ ? std::min(src.phys_height_ - 1, src_y >> 1) : src_y;
        for (int px = x0; px < x1; ++px) {
            int src_x = static_cast<int>(std::floor(sx + (px - dx) * scale_x));
            if (src_x < 0 || src_x >= src.width_) continue;
            int phys_x = src.half_res_ ? std::min(src.phys_width_ - 1, src_x >> 1) : src_x;
            RGBA c = src.read_pixel(phys_x, phys_y);
            if (c.a == 0 && state_.composite == CompositeOp::SourceOver) continue;
            blend_pixel(px, py, c);
        }
    }
    mark_dirty(x0, y0, x1, y1);
}

float Canvas2D::measure_text(const std::string& text) const {
    if (!g_font.loaded || text.empty()) {
        return static_cast<float>(text.size()) * state_.font_size * 0.55f;
    }
    float scale = stbtt_ScaleForMappingEmToPixels(&g_font.info, state_.font_size);
    float total = 0.0f;
    size_t i = 0;
    while (i < text.size()) {
        uint32_t cp = next_utf8(text, i);
        if (cp < 128) {
            total += g_font.ascii_adv[cp] * scale;
        } else {
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&g_font.info, static_cast<int>(cp), &adv, &lsb);
            total += adv * scale;
        }
    }
    return total;
}

void Canvas2D::draw_text_impl(const std::string& text, float x, float y, float max_width, RGBA color, bool is_stroke) {
    if (!g_font.loaded || text.empty()) return;
    if (!ensure_pixels_allocated()) return;

    float measured = measure_text(text);
    float x_scale = 1.0f;
    if (max_width > 0.0f && measured > max_width && measured > 1.0f) {
        x_scale = max_width / measured;
        measured = max_width;
    }

    float start_x = x;
    if (state_.text_align == "center") start_x -= measured * 0.5f;
    else if (state_.text_align == "right" || state_.text_align == "end") start_x -= measured;

    float scale = stbtt_ScaleForMappingEmToPixels(&g_font.info, state_.font_size);
    int ascent = g_font.ascent;
    int descent = g_font.descent;

    float baseline_y = y;
    if (state_.text_baseline == "top") baseline_y = y + ascent * scale;
    else if (state_.text_baseline == "middle") baseline_y = y + (ascent + descent) * 0.5f * scale;
    else if (state_.text_baseline == "bottom") baseline_y = y + descent * scale;

    float pen_x = start_x;
    size_t i = 0;
    uint32_t prev = 0;
    int outline = is_stroke ? std::max(1, static_cast<int>(std::round(state_.line_width * 0.45f))) : 0;
    bool use_cache = (x_scale > 0.999f);

    int dmin_x = width_, dmin_y = height_, dmax_x = 0, dmax_y = 0;

    while (i < text.size()) {
        uint32_t cp = next_utf8(text, i);
        if (prev) {
            pen_x += stbtt_GetCodepointKernAdvance(&g_font.info, static_cast<int>(prev), static_cast<int>(cp)) * scale * x_scale;
        }

        if (use_cache) {
            const CachedGlyph& g = get_cached_glyph(cp, state_.font_size, scale, outline);
            if (!g.alpha.empty()) {
                int base_px = static_cast<int>(std::floor(pen_x)) + g.xoff;
                int base_py = static_cast<int>(std::floor(baseline_y)) + g.yoff;
                if (base_px < dmin_x) dmin_x = base_px;
                if (base_py < dmin_y) dmin_y = base_py;
                if (base_px + g.gw > dmax_x) dmax_x = base_px + g.gw;
                if (base_py + g.gh > dmax_y) dmax_y = base_py + g.gh;

                const uint8_t* alpha_ptr = g.alpha.data();
                for (int gy = 0; gy < g.gh; ++gy) {
                    int py = base_py + gy;
                    if (py < 0 || py >= height_) continue;
                    const uint8_t* row = alpha_ptr + static_cast<size_t>(gy) * g.gw;
                    for (int gx = 0; gx < g.gw; ++gx) {
                        uint8_t cov = row[gx];
                        if (cov == 0) continue;
                        RGBA px_col{color.r, color.g, color.b, static_cast<uint8_t>((color.a * cov) / 255)};
                        blend_pixel(base_px + gx, py, px_col);
                    }
                }
            }
            pen_x += g.adv * scale;
        } else {
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&g_font.info, static_cast<int>(cp), &adv, &lsb);

            int gw = 0, gh = 0, xoff = 0, yoff = 0;
            unsigned char* bmp = stbtt_GetCodepointBitmap(&g_font.info, scale * x_scale, scale,
                                                          static_cast<int>(cp), &gw, &gh, &xoff, &yoff);
            if (bmp) {
                int base_px = static_cast<int>(std::floor(pen_x)) + xoff;
                int base_py = static_cast<int>(std::floor(baseline_y)) + yoff;
                if (base_px - outline < dmin_x) dmin_x = base_px - outline;
                if (base_py - outline < dmin_y) dmin_y = base_py - outline;
                if (base_px + gw + outline > dmax_x) dmax_x = base_px + gw + outline;
                if (base_py + gh + outline > dmax_y) dmax_y = base_py + gh + outline;

                for (int gy = 0; gy < gh; ++gy) {
                    for (int gx = 0; gx < gw; ++gx) {
                        uint8_t cov = bmp[gy * gw + gx];
                        if (cov == 0) continue;
                        RGBA px_col{color.r, color.g, color.b, static_cast<uint8_t>((color.a * cov) / 255)};
                        if (outline == 0) {
                            blend_pixel(base_px + gx, base_py + gy, px_col);
                        } else {
                            for (int oy = -outline; oy <= outline; ++oy) {
                                for (int ox = -outline; ox <= outline; ++ox) {
                                    if (ox * ox + oy * oy <= outline * outline + 1) {
                                        blend_pixel(base_px + gx + ox, base_py + gy + oy, px_col);
                                    }
                                }
                            }
                        }
                    }
                }
                stbtt_FreeBitmap(bmp, nullptr);
            }
            pen_x += adv * scale * x_scale;
        }
        prev = cp;
    }
    if (dmin_x < dmax_x && dmin_y < dmax_y) {
        mark_dirty(dmin_x, dmin_y, dmax_x, dmax_y);
    }
}

void Canvas2D::fill_text(const std::string& text, float x, float y, float max_width) {
    draw_text_impl(text, x, y, max_width, state_.fill_color, false);
}

void Canvas2D::stroke_text(const std::string& text, float x, float y, float max_width) {
    draw_text_impl(text, x, y, max_width, state_.stroke_color, true);
}

void Canvas2D::get_image_data(int x, int y, int w, int h, std::vector<uint8_t>& out) const {
    out.assign(static_cast<size_t>(std::max(0, w)) * static_cast<size_t>(std::max(0, h)) * 4, 0);
    if (is_empty_transparent()) return;
    if (!ensure_pixels_loaded()) return;
    for (int py = 0; py < h; ++py) {
        int sy = y + py;
        if (sy < 0 || sy >= height_) continue;
        int phys_y = half_res_ ? std::min(phys_height_ - 1, sy >> 1) : sy;
        for (int px = 0; px < w; ++px) {
            int sx = x + px;
            if (sx < 0 || sx >= width_) continue;
            int phys_x = half_res_ ? std::min(phys_width_ - 1, sx >> 1) : sx;
            RGBA c = read_pixel(phys_x, phys_y);
            uint8_t* dp = &out[(static_cast<size_t>(py) * w + px) * 4];
            dp[0] = c.r; dp[1] = c.g; dp[2] = c.b; dp[3] = c.a;
        }
    }
}

void Canvas2D::put_image_data(const uint8_t* data, int x, int y, int w, int h) {
    if (!data) return;
    if (!ensure_pixels_allocated()) return;
    for (int py = 0; py < h; ++py) {
        int dy = y + py;
        if (dy < 0 || dy >= height_) continue;
        for (int px = 0; px < w; ++px) {
            int dx = x + px;
            if (dx < 0 || dx >= width_) continue;
            const uint8_t* sp = &data[(static_cast<size_t>(py) * w + px) * 4];
            uint8_t* dp = &pixels_[(static_cast<size_t>(dy) * width_ + dx) * 4];
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = sp[3];
        }
    }
    mark_dirty(x, y, x + w, y + h);
}

void Canvas2D::adjust_tone(int r, int g, int b) {
    if ((r == 0 && g == 0 && b == 0) || width_ <= 0 || height_ <= 0) return;
    if (is_empty_transparent()) return;
    if (!ensure_pixels_loaded()) return;
    source_path_.clear(); // Becoming mutable
    size_t count = static_cast<size_t>(phys_width_) * static_cast<size_t>(phys_height_);
    if (format_ == PixelFormat::RGBA8888) {
        uint8_t* p = pixels_.data();
        for (size_t i = 0; i < count; ++i, p += 4) {
            if (p[3] == 0) continue;
            p[0] = clamp_u8(static_cast<int>(p[0]) + r);
            p[1] = clamp_u8(static_cast<int>(p[1]) + g);
            p[2] = clamp_u8(static_cast<int>(p[2]) + b);
        }
    } else if (format_ == PixelFormat::RGB565) {
        uint16_t* p = reinterpret_cast<uint16_t*>(pixels_.data());
        for (size_t i = 0; i < count; ++i) {
            uint16_t v = p[i];
            int r8 = (((v >> 11) & 0x1F) << 3) + r;
            int g8 = (((v >> 5) & 0x3F) << 2) + g;
            int b8 = ((v & 0x1F) << 3) + b;
            uint16_t nr = static_cast<uint16_t>(clamp_u8(r8) >> 3);
            uint16_t ng = static_cast<uint16_t>(clamp_u8(g8) >> 2);
            uint16_t nb = static_cast<uint16_t>(clamp_u8(b8) >> 3);
            p[i] = static_cast<uint16_t>((nr << 11) | (ng << 5) | nb);
        }
    } else if (format_ == PixelFormat::RGBA4444) {
        uint16_t* p = reinterpret_cast<uint16_t*>(pixels_.data());
        for (size_t i = 0; i < count; ++i) {
            uint16_t v = p[i];
            uint16_t a4 = v & 0x0F;
            if (a4 == 0) continue;
            int r8 = (((v >> 12) & 0x0F) * 17) + r;
            int g8 = (((v >> 8) & 0x0F) * 17) + g;
            int b8 = (((v >> 4) & 0x0F) * 17) + b;
            uint16_t nr = static_cast<uint16_t>(clamp_u8(r8) >> 4);
            uint16_t ng = static_cast<uint16_t>(clamp_u8(g8) >> 4);
            uint16_t nb = static_cast<uint16_t>(clamp_u8(b8) >> 4);
            p[i] = static_cast<uint16_t>((nr << 12) | (ng << 8) | (nb << 4) | a4);
        }
    }
    mark_all_dirty();
}
