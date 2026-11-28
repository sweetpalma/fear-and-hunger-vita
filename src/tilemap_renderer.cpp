#include "tilemap_renderer.h"
#include "hermes/runtime.h"
#include "renderer.h"

#include <SDL.h>
#include <cmath>

namespace {

constexpr int kTileW = 48;
constexpr int kTileH = 48;

inline bool is_visible_tile(int32_t id) { return id > 0 && id < 8192; }
inline bool is_autotile(int32_t id) { return id >= 2048; }
inline int get_autotile_kind(int32_t id) { return (id - 2048) / 48; }
inline int get_autotile_shape(int32_t id) { return (id - 2048) % 48; }
inline bool is_tile_a1(int32_t id) { return id >= 2048 && id < 2816; }
inline bool is_tile_a2(int32_t id) { return id >= 2816 && id < 4352; }
inline bool is_tile_a3(int32_t id) { return id >= 4352 && id < 5888; }
inline bool is_tile_a4(int32_t id) { return id >= 5888 && id < 8192; }
inline bool is_tile_a5(int32_t id) { return id >= 1536 && id < 2048; }
inline bool is_shadowing_tile(int32_t id) { return is_tile_a3(id) || is_tile_a4(id); }

inline int floor_mod(int a, int n) {
    int r = a % n;
    return r < 0 ? r + n : r;
}

static const uint8_t kFloorAutotileTable[48][4][2] = {
    {{2,4},{1,4},{2,3},{1,3}}, {{2,0},{1,4},{2,3},{1,3}},
    {{2,4},{3,0},{2,3},{1,3}}, {{2,0},{3,0},{2,3},{1,3}},
    {{2,4},{1,4},{2,3},{3,1}}, {{2,0},{1,4},{2,3},{3,1}},
    {{2,4},{3,0},{2,3},{3,1}}, {{2,0},{3,0},{2,3},{3,1}},
    {{2,4},{1,4},{2,1},{1,3}}, {{2,0},{1,4},{2,1},{1,3}},
    {{2,4},{3,0},{2,1},{1,3}}, {{2,0},{3,0},{2,1},{1,3}},
    {{2,4},{1,4},{2,1},{3,1}}, {{2,0},{1,4},{2,1},{3,1}},
    {{2,4},{3,0},{2,1},{3,1}}, {{2,0},{3,0},{2,1},{3,1}},
    {{0,4},{1,4},{0,3},{1,3}}, {{0,4},{3,0},{0,3},{1,3}},
    {{0,4},{1,4},{0,3},{3,1}}, {{0,4},{3,0},{0,3},{3,1}},
    {{2,2},{1,2},{2,3},{1,3}}, {{2,2},{1,2},{2,3},{3,1}},
    {{2,2},{1,2},{2,1},{1,3}}, {{2,2},{1,2},{2,1},{3,1}},
    {{2,4},{3,4},{2,3},{3,3}}, {{2,4},{3,4},{2,1},{3,3}},
    {{2,0},{3,4},{2,3},{3,3}}, {{2,0},{3,4},{2,1},{3,3}},
    {{2,4},{1,4},{2,5},{1,5}}, {{2,0},{1,4},{2,5},{1,5}},
    {{2,4},{3,0},{2,5},{1,5}}, {{2,0},{3,0},{2,5},{1,5}},
    {{0,4},{3,4},{0,3},{3,3}}, {{2,2},{1,2},{2,5},{1,5}},
    {{0,2},{1,2},{0,3},{1,3}}, {{0,2},{1,2},{0,3},{3,1}},
    {{2,2},{3,2},{2,3},{3,3}}, {{2,2},{3,2},{2,1},{3,3}},
    {{2,4},{3,4},{2,5},{3,5}}, {{2,0},{3,4},{2,5},{3,5}},
    {{0,4},{1,4},{0,5},{1,5}}, {{0,4},{3,0},{0,5},{1,5}},
    {{0,2},{3,2},{0,3},{3,3}}, {{0,2},{1,2},{0,5},{1,5}},
    {{0,4},{3,4},{0,5},{3,5}}, {{2,2},{3,2},{2,5},{3,5}},
    {{0,2},{3,2},{0,5},{3,5}}, {{0,0},{1,0},{0,1},{1,1}},
};

static const uint8_t kWallAutotileTable[16][4][2] = {
    {{2,2},{1,2},{2,1},{1,1}}, {{0,2},{1,2},{0,1},{1,1}},
    {{2,0},{1,0},{2,1},{1,1}}, {{0,0},{1,0},{0,1},{1,1}},
    {{2,2},{3,2},{2,1},{3,1}}, {{0,2},{3,2},{0,1},{3,1}},
    {{2,0},{3,0},{2,1},{3,1}}, {{0,0},{3,0},{0,1},{3,1}},
    {{2,2},{1,2},{2,3},{1,3}}, {{0,2},{1,2},{0,3},{1,3}},
    {{2,0},{1,0},{2,3},{1,3}}, {{0,0},{1,0},{0,3},{1,3}},
    {{2,2},{3,2},{2,3},{3,3}}, {{0,2},{3,2},{0,3},{3,3}},
    {{2,0},{3,0},{2,3},{3,3}}, {{0,0},{3,0},{0,3},{3,3}},
};

static const uint8_t kWaterfallAutotileTable[4][4][2] = {
    {{2,0},{1,0},{2,1},{1,1}}, {{0,0},{1,0},{0,1},{1,1}},
    {{2,0},{3,0},{2,1},{3,1}}, {{0,0},{3,0},{0,1},{3,1}},
};

} // namespace

void TilemapRenderer::set_data(int map_w, int map_h, std::vector<int32_t> data) {
    map_w_ = map_w;
    map_h_ = map_h;
    data_ = std::move(data);
}

void TilemapRenderer::set_flags(std::vector<int32_t> flags) {
    flags_ = std::move(flags);
}

int32_t TilemapRenderer::read_map_data(int x, int y, int z, bool horiz_wrap, bool vert_wrap) const {
    if (map_w_ <= 0 || map_h_ <= 0 || data_.empty()) return 0;
    if (horiz_wrap) x = floor_mod(x, map_w_);
    if (vert_wrap) y = floor_mod(y, map_h_);
    if (x < 0 || x >= map_w_ || y < 0 || y >= map_h_) return 0;
    size_t idx = static_cast<size_t>((z * map_h_ + y) * map_w_ + x);
    return idx < data_.size() ? data_[idx] : 0;
}

bool TilemapRenderer::is_higher_tile(int32_t tile_id) const {
    if (tile_id < 0 || static_cast<size_t>(tile_id) >= flags_.size()) return false;
    return (flags_[tile_id] & 0x10) != 0;
}

bool TilemapRenderer::is_table_tile(int32_t tile_id) const {
    if (!is_tile_a2(tile_id)) return false;
    if (static_cast<size_t>(tile_id) >= flags_.size()) return false;
    return (flags_[tile_id] & 0x80) != 0;
}

void TilemapRenderer::queue_normal_tile(int32_t tile_id, float dx, float dy,
                                        std::vector<Renderer::Quad> buckets[9]) const {
    int set_num = is_tile_a5(tile_id) ? 4 : (5 + (tile_id / 256));
    if (set_num < 0 || set_num >= 9) return;
    float sx = static_cast<float>(((tile_id / 128) % 2 * 8 + tile_id % 8) * kTileW);
    float sy = static_cast<float>((((tile_id % 256) / 8) % 16) * kTileH);
    buckets[set_num].push_back(Renderer::Quad{sx, sy, kTileW, kTileH, dx, dy, kTileW, kTileH});
}

void TilemapRenderer::queue_autotile(int32_t tile_id, float dx, float dy,
                                     int anim_frame,
                                     std::vector<Renderer::Quad> buckets[9]) const {
    int kind = get_autotile_kind(tile_id);
    int shape = get_autotile_shape(tile_id);
    int tx = kind % 8;
    int ty = kind / 8;
    int bx = 0, by = 0;
    int set_num = 0;
    bool is_table = false;
    const uint8_t (*table)[2] = nullptr;

    if (is_tile_a1(tile_id)) {
        static const int kWaterIdx[4] = {0, 1, 2, 1};
        int water_idx = kWaterIdx[floor_mod(anim_frame, 4)];
        set_num = 0;
        if (kind == 0) {
            bx = water_idx * 2; by = 0;
            if (shape < 48) table = kFloorAutotileTable[shape];
        } else if (kind == 1) {
            bx = water_idx * 2; by = 3;
            if (shape < 48) table = kFloorAutotileTable[shape];
        } else if (kind == 2) {
            bx = 6; by = 0;
            if (shape < 48) table = kFloorAutotileTable[shape];
        } else if (kind == 3) {
            bx = 6; by = 3;
            if (shape < 48) table = kFloorAutotileTable[shape];
        } else {
            bx = (tx / 4) * 8;
            by = ty * 6 + ((tx / 2) % 2) * 3;
            if (kind % 2 == 0) {
                bx += water_idx * 2;
                if (shape < 48) table = kFloorAutotileTable[shape];
            } else {
                bx += 6;
                by += floor_mod(anim_frame, 3);
                if (shape < 4) table = kWaterfallAutotileTable[shape];
            }
        }
    } else if (is_tile_a2(tile_id)) {
        set_num = 1;
        bx = tx * 2;
        by = (ty - 2) * 3;
        is_table = is_table_tile(tile_id);
        if (shape < 48) table = kFloorAutotileTable[shape];
    } else if (is_tile_a3(tile_id)) {
        set_num = 2;
        bx = tx * 2;
        by = (ty - 6) * 2;
        if (shape < 16) table = kWallAutotileTable[shape];
    } else if (is_tile_a4(tile_id)) {
        set_num = 3;
        bx = tx * 2;
        by = static_cast<int>(std::floor((ty - 10) * 2.5 + (ty % 2 == 1 ? 0.5 : 0.0)));
        if (ty % 2 == 1) {
            if (shape < 16) table = kWallAutotileTable[shape];
        } else {
            if (shape < 48) table = kFloorAutotileTable[shape];
        }
    }

    if (!table) return;
    auto& out = buckets[set_num];

    constexpr float w1 = kTileW / 2.0f;
    constexpr float h1 = kTileH / 2.0f;
    static const int kTableFlip[4] = {0, 3, 2, 1};

    for (int i = 0; i < 4; ++i) {
        int qsx = table[i][0];
        int qsy = table[i][1];
        float sx1 = (bx * 2 + qsx) * w1;
        float sy1 = (by * 2 + qsy) * h1;
        float dx1 = dx + (i % 2) * w1;
        float dy1 = dy + (i / 2) * h1;
        if (is_table && (qsy == 1 || qsy == 5)) {
            int qsx2 = (qsy == 1 && qsx < 4) ? kTableFlip[qsx] : qsx;
            float sx2 = (bx * 2 + qsx2) * w1;
            float sy2 = (by * 2 + 3) * h1;
            out.push_back(Renderer::Quad{sx2, sy2, w1, h1, dx1, dy1, w1, h1});
            out.push_back(Renderer::Quad{sx1, sy1, w1, h1 * 0.5f, dx1, dy1 + h1 * 0.5f, w1, h1 * 0.5f});
        } else {
            out.push_back(Renderer::Quad{sx1, sy1, w1, h1, dx1, dy1, w1, h1});
        }
    }
}

void TilemapRenderer::queue_table_edge(int32_t tile_id, float dx, float dy,
                                       std::vector<Renderer::Quad>& bucket) const {
    if (!is_tile_a2(tile_id)) return;
    int kind = get_autotile_kind(tile_id);
    int shape = get_autotile_shape(tile_id);
    if (shape < 0 || shape >= 48) return;

    int bx = (kind % 8) * 2;
    int by = (kind / 8 - 2) * 3;
    const auto& table = kFloorAutotileTable[shape];
    constexpr float w1 = kTileW / 2.0f;
    constexpr float h1 = kTileH / 2.0f;

    for (int i = 0; i < 2; ++i) {
        int qsx = table[2 + i][0];
        int qsy = table[2 + i][1];
        float sx1 = (bx * 2 + qsx) * w1;
        float sy1 = (by * 2 + qsy) * h1 + h1 * 0.5f;
        float dx1 = dx + (i % 2) * w1;
        bucket.push_back(Renderer::Quad{sx1, sy1, w1, h1 * 0.5f, dx1, dy, w1, h1 * 0.5f});
    }
}

void TilemapRenderer::queue_tile(int32_t tile_id, float dx, float dy, int anim_frame,
                                 std::vector<Renderer::Quad> buckets[9]) const {
    if (!is_visible_tile(tile_id)) return;
    if (is_autotile(tile_id)) {
        queue_autotile(tile_id, dx, dy, anim_frame, buckets);
    } else {
        queue_normal_tile(tile_id, dx, dy, buckets);
    }
}

void TilemapRenderer::flush_buckets(JsRuntime& js, Renderer& renderer, float alpha,
                                    const int bitmap_ids[9],
                                    std::vector<Renderer::Quad> buckets[9]) const {
    for (int s = 0; s < 9; ++s) {
        if (buckets[s].empty()) continue;
        int cid = bitmap_ids[s];
        if (cid > 0) {
            if (Canvas2D* src = js.get_canvas(cid)) {
                renderer.draw_canvas_batch(cid, *src, buckets[s].data(), buckets[s].size(), alpha);
            }
        }
        buckets[s].clear();
    }
}

void TilemapRenderer::render_layer(JsRuntime& js, Renderer& renderer,
                                   int layer,
                                   float origin_x, float origin_y,
                                   int anim_frame,
                                   bool horiz_wrap, bool vert_wrap,
                                   float offset_x, float offset_y,
                                   float alpha,
                                   const int bitmap_ids[9]) const {
    if (map_w_ <= 0 || map_h_ <= 0 || data_.empty() || alpha <= 0.0f) return;

    int ox = static_cast<int>(std::floor(origin_x));
    int oy = static_cast<int>(std::floor(origin_y));
    int start_x = static_cast<int>(std::floor(static_cast<double>(ox) / kTileW));
    int start_y = static_cast<int>(std::floor(static_cast<double>(oy) / kTileH));
    int cols = (renderer.logical_width() / kTileW) + 2;
    int rows = (renderer.logical_height() / kTileH) + 2;

    for (int s = 0; s < 9; ++s) buckets_[s].clear();

    auto render_z_plane = [&](int z, bool want_higher) {
        for (int y = 0; y < rows; ++y) {
            int my = start_y + y;
            float dy = offset_y + static_cast<float>(my * kTileH - oy);
            for (int x = 0; x < cols; ++x) {
                int mx = start_x + x;
                int32_t tid = read_map_data(mx, my, z, horiz_wrap, vert_wrap);
                if (!is_visible_tile(tid)) continue;
                if (is_higher_tile(tid) != want_higher) continue;
                float dx = offset_x + static_cast<float>(mx * kTileW - ox);
                queue_tile(tid, dx, dy, anim_frame, buckets_);
            }
        }
        flush_buckets(js, renderer, alpha, bitmap_ids, buckets_);
    };

    if (layer == 0) {
        // 1. z=0 and z=1 lower tiles (each plane batched by tileset texture)
        render_z_plane(0, false);
        render_z_plane(1, false);

        // 2. All shadows in one batched SDL_RenderFillRectsF call
        static std::vector<SDL_FRect> shadow_rects;
        shadow_rects.clear();
        constexpr float w1 = kTileW / 2.0f;
        constexpr float h1 = kTileH / 2.0f;
        for (int y = 0; y < rows; ++y) {
            int my = start_y + y;
            float dy = offset_y + static_cast<float>(my * kTileH - oy);
            for (int x = 0; x < cols; ++x) {
                int mx = start_x + x;
                int32_t shadow = read_map_data(mx, my, 4, horiz_wrap, vert_wrap);
                if ((shadow & 0x0f) == 0) continue;
                float dx = offset_x + static_cast<float>(mx * kTileW - ox);
                for (int i = 0; i < 4; ++i) {
                    if (shadow & (1 << i)) {
                        shadow_rects.push_back(SDL_FRect{dx + (i % 2) * w1, dy + (i / 2) * h1, w1, h1});
                    }
                }
            }
        }
        if (!shadow_rects.empty()) {
            uint8_t a8 = static_cast<uint8_t>(128.0f * alpha);
            renderer.draw_solid_rects_batch(shadow_rects.data(), shadow_rects.size(), 0, 0, 0, a8);
        }

        // 3. All table edges in one batched draw call (tileset 1 / A2)
        if (bitmap_ids[1] > 0) {
            for (int y = 0; y < rows; ++y) {
                int my = start_y + y;
                float dy = offset_y + static_cast<float>(my * kTileH - oy);
                for (int x = 0; x < cols; ++x) {
                    int mx = start_x + x;
                    int32_t upper_t1 = read_map_data(mx, my - 1, 1, horiz_wrap, vert_wrap);
                    if (!is_table_tile(upper_t1)) continue;
                    int32_t t1 = read_map_data(mx, my, 1, horiz_wrap, vert_wrap);
                    int32_t t0 = read_map_data(mx, my, 0, horiz_wrap, vert_wrap);
                    if (!is_table_tile(t1) && !is_shadowing_tile(t0)) {
                        float dx = offset_x + static_cast<float>(mx * kTileW - ox);
                        queue_table_edge(upper_t1, dx, dy, buckets_[1]);
                    }
                }
            }
            flush_buckets(js, renderer, alpha, bitmap_ids, buckets_);
        }

        // 4. z=2 and z=3 lower tiles
        render_z_plane(2, false);
        render_z_plane(3, false);
    } else {
        // Upper layer: z=0..3 higher tiles
        render_z_plane(0, true);
        render_z_plane(1, true);
        render_z_plane(2, true);
        render_z_plane(3, true);
    }
}
