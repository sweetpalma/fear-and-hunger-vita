#pragma once

#include <cstdint>
#include <vector>

class JsRuntime;
class Renderer;

class TilemapRenderer {
public:
    void set_data(int map_w, int map_h, std::vector<int32_t> data);
    void set_flags(std::vector<int32_t> flags);

    // Render lower (layer == 0) or upper (layer == 1) tile layer directly via GPU quads
    void render_layer(JsRuntime& js, Renderer& renderer,
                      int layer,
                      float origin_x, float origin_y,
                      int anim_frame,
                      bool horiz_wrap, bool vert_wrap,
                      float offset_x, float offset_y,
                      float alpha,
                      const int bitmap_ids[9]) const;

private:
    int32_t read_map_data(int x, int y, int z, bool horiz_wrap, bool vert_wrap) const;
    bool is_higher_tile(int32_t tile_id) const;
    bool is_table_tile(int32_t tile_id) const;

    void draw_tile(JsRuntime& js, Renderer& renderer,
                   int32_t tile_id, float dx, float dy,
                   int anim_frame, float alpha,
                   const int bitmap_ids[9]) const;
    void draw_normal_tile(JsRuntime& js, Renderer& renderer,
                          int32_t tile_id, float dx, float dy,
                          float alpha, const int bitmap_ids[9]) const;
    void draw_autotile(JsRuntime& js, Renderer& renderer,
                       int32_t tile_id, float dx, float dy,
                       int anim_frame, float alpha,
                       const int bitmap_ids[9]) const;
    void draw_table_edge(JsRuntime& js, Renderer& renderer,
                         int32_t tile_id, float dx, float dy,
                         float alpha, const int bitmap_ids[9]) const;
    void draw_shadow(Renderer& renderer, int32_t shadow_bits,
                     float dx, float dy, float alpha) const;

    int map_w_ = 0;
    int map_h_ = 0;
    std::vector<int32_t> data_;
    std::vector<int32_t> flags_;
};
