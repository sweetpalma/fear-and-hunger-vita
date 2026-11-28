#pragma once

#include "renderer.h"

#include <cstdint>
#include <vector>

class JsRuntime;

class TilemapRenderer {
public:
    void set_data(int map_w, int map_h, std::vector<int32_t> data);
    void set_flags(std::vector<int32_t> flags);

    // Render lower (layer == 0) or upper (layer == 1) tile layer directly via batched GPU quads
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

    void queue_tile(int32_t tile_id, float dx, float dy, int anim_frame,
                    std::vector<Renderer::Quad> buckets[9]) const;
    void queue_normal_tile(int32_t tile_id, float dx, float dy,
                           std::vector<Renderer::Quad> buckets[9]) const;
    void queue_autotile(int32_t tile_id, float dx, float dy, int anim_frame,
                        std::vector<Renderer::Quad> buckets[9]) const;
    void queue_table_edge(int32_t tile_id, float dx, float dy,
                          std::vector<Renderer::Quad>& bucket) const;
    void flush_buckets(JsRuntime& js, Renderer& renderer, float alpha,
                       const int bitmap_ids[9],
                       std::vector<Renderer::Quad> buckets[9]) const;

    int map_w_ = 0;
    int map_h_ = 0;
    std::vector<int32_t> data_;
    std::vector<int32_t> flags_;

    // Reusable per-frame scratch buffers (zero heap allocations per frame)
    mutable std::vector<Renderer::Quad> buckets_[9];
};
