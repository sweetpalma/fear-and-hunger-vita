#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct RGBA {
    uint8_t r = 0, g = 0, b = 0, a = 255;
};

struct GradientStop {
    float offset;
    RGBA color;
};

struct Gradient {
    bool is_radial = false;
    float x0 = 0, y0 = 0, r0 = 0;
    float x1 = 0, y1 = 0, r1 = 0;
    std::vector<GradientStop> stops;
    RGBA sample(float t) const;
};

enum class CompositeOp {
    SourceOver,
    Copy,
    DestinationOut,
    SourceAtop,
    Lighter,
    Multiply,
    Screen
};

struct CanvasState {
    RGBA fill_color{255, 255, 255, 255};
    RGBA stroke_color{0, 0, 0, 255};
    bool use_fill_gradient = false;
    Gradient fill_gradient;
    float global_alpha = 1.0f;
    float line_width = 1.0f;
    float font_size = 28.0f;
    std::string text_align = "left";
    std::string text_baseline = "alphabetic";
    CompositeOp composite = CompositeOp::SourceOver;
    bool has_clip = false;
    int clip_x = 0, clip_y = 0, clip_w = 0, clip_h = 0;
};

enum class PixelFormat : uint8_t {
    RGBA8888 = 0, // 4 bytes/px: R, G, B, A
    RGB565   = 1, // 2 bytes/px: uint16_t (R5<<11 | G6<<5 | B5)
    RGBA4444 = 2  // 2 bytes/px: uint16_t (R4<<12 | G4<<8 | B4<<4 | A4)
};

class Canvas2D {
public:
    Canvas2D(int w, int h);

    int width() const { return width_; }
    int height() const { return height_; }
    int phys_width() const { return phys_width_; }
    int phys_height() const { return phys_height_; }
    bool is_half_res() const { return half_res_; }
    PixelFormat format() const { return format_; }
    int bytes_per_pixel() const { return format_ == PixelFormat::RGBA8888 ? 4 : 2; }
    size_t byte_size() const { return pixels_.size(); }
    bool is_file_backed() const { return !source_path_.empty(); }
    bool is_empty_transparent() const { return pixels_.empty() && source_path_.empty(); }
    uint64_t version() const { return version_; }
    const uint8_t* pixels() const { return pixels_.data(); }
    uint8_t* pixels_mut() { ensure_pixels_allocated(); mark_all_dirty(); return pixels_.data(); }
    bool consume_dirty_rect(int& x, int& y, int& w, int& h) const;

    void resize(int w, int h);
    bool load_from_image_file(const std::string& full_path);
    bool ensure_pixels_loaded() const;
    void unload_cpu_pixels() const;
    void adjust_tone(int r, int g, int b);

    // State
    void save();
    void restore();
    void set_fill_color(const std::string& css);
    void set_fill_gradient(const Gradient& g);
    void set_stroke_color(const std::string& css);
    void set_global_alpha(float a);
    void set_line_width(float w);
    void set_font(const std::string& css_font);
    void set_text_align(const std::string& align);
    void set_text_baseline(const std::string& baseline);
    void set_composite(const std::string& op);

    // Drawing
    void clear_rect(float x, float y, float w, float h);
    void fill_rect(float x, float y, float w, float h);
    void stroke_rect(float x, float y, float w, float h);
    void draw_image(const Canvas2D& src,
                    float sx, float sy, float sw, float sh,
                    float dx, float dy, float dw, float dh);
    void fill_circle(float cx, float cy, float radius);

    // Text
    float measure_text(const std::string& text) const;
    void fill_text(const std::string& text, float x, float y, float max_width = -1.0f);
    void stroke_text(const std::string& text, float x, float y, float max_width = -1.0f);

    // Clip
    void set_clip_rect(int x, int y, int w, int h);

    // Pixel access
    void get_image_data(int x, int y, int w, int h, std::vector<uint8_t>& out) const;
    void put_image_data(const uint8_t* data, int x, int y, int w, int h);

    // Helpers
    static RGBA parse_css_color(const std::string& css);
    static bool load_default_font(const std::string& ttf_path);

private:
    bool ensure_pixels_allocated();
    void ensure_rgba8888();
    RGBA read_pixel(int phys_x, int phys_y) const;
    void blend_pixel(int x, int y, RGBA src);
    void draw_text_impl(const std::string& text, float x, float y, float max_width, RGBA color, bool is_stroke);
    void mark_dirty(int x0, int y0, int x1, int y1);
    void mark_all_dirty();

    int width_ = 0;
    int height_ = 0;
    mutable int phys_width_ = 0;
    mutable int phys_height_ = 0;
    mutable bool half_res_ = false;
    mutable PixelFormat format_ = PixelFormat::RGBA8888;
    std::string source_path_;
    uint64_t version_ = 1;
    mutable bool dirty_ = true;
    mutable int dirty_x0_ = 0, dirty_y0_ = 0, dirty_x1_ = 0, dirty_y1_ = 0;
    mutable std::vector<uint8_t> pixels_;
    CanvasState state_;
    std::vector<CanvasState> stack_;
};
