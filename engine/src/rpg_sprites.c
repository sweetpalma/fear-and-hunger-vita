#include "rpg_sprites.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* RPG Maker MV Tile ID constants */
#define TILE_ID_B  0
#define TILE_ID_C  256
#define TILE_ID_D  512
#define TILE_ID_E  768
#define TILE_ID_A5 1536
#define TILE_ID_A1 2048
#define TILE_ID_A2 2816
#define TILE_ID_A3 4352
#define TILE_ID_A4 5888
#define TILE_ID_MAX 8192

/* RPG Maker MV standard autotile 24x24 quarter-tile tables */
static const uint8_t FLOOR_TABLE[48][4][2] = {
    {{2,4},{1,4},{2,3},{1,3}}, {{2,0},{1,4},{2,3},{1,3}}, {{2,4},{3,0},{2,3},{1,3}}, {{2,0},{3,0},{2,3},{1,3}},
    {{2,4},{1,4},{2,3},{3,1}}, {{2,0},{1,4},{2,3},{3,1}}, {{2,4},{3,0},{2,3},{3,1}}, {{2,0},{3,0},{2,3},{3,1}},
    {{2,4},{1,4},{2,1},{1,3}}, {{2,0},{1,4},{2,1},{1,3}}, {{2,4},{3,0},{2,1},{1,3}}, {{2,0},{3,0},{2,1},{1,3}},
    {{2,4},{1,4},{2,1},{3,1}}, {{2,0},{1,4},{2,1},{3,1}}, {{2,4},{3,0},{2,1},{3,1}}, {{2,0},{3,0},{2,1},{3,1}},
    {{0,4},{1,4},{0,3},{1,3}}, {{0,4},{3,0},{0,3},{1,3}}, {{0,4},{1,4},{0,3},{3,1}}, {{0,4},{3,0},{0,3},{3,1}},
    {{2,2},{1,2},{2,3},{1,3}}, {{2,2},{1,2},{2,3},{3,1}}, {{2,2},{1,2},{2,1},{1,3}}, {{2,2},{1,2},{2,1},{3,1}},
    {{2,4},{3,4},{2,3},{3,3}}, {{2,4},{3,4},{2,1},{3,3}}, {{2,0},{3,4},{2,3},{3,3}}, {{2,0},{3,4},{2,1},{3,3}},
    {{2,4},{1,4},{2,5},{1,5}}, {{2,0},{1,4},{2,5},{1,5}}, {{2,4},{3,0},{2,5},{1,5}}, {{2,0},{3,0},{2,5},{1,5}},
    {{0,4},{3,4},{0,3},{3,3}}, {{2,2},{1,2},{2,5},{1,5}}, {{0,2},{1,2},{0,3},{1,3}}, {{0,2},{1,2},{0,3},{3,1}},
    {{2,2},{3,2},{2,3},{3,3}}, {{2,2},{3,2},{2,1},{3,3}}, {{2,4},{3,4},{2,5},{3,5}}, {{2,0},{3,4},{2,5},{3,5}},
    {{0,4},{1,4},{0,5},{1,5}}, {{0,4},{3,0},{0,5},{1,5}}, {{0,2},{3,2},{0,3},{3,3}}, {{0,2},{1,2},{0,5},{1,5}},
    {{0,4},{3,4},{0,5},{3,5}}, {{2,2},{3,2},{2,5},{3,5}}, {{0,2},{3,2},{0,5},{3,5}}, {{0,0},{1,0},{0,1},{1,1}}
};

static const uint8_t WALL_TABLE[16][4][2] = {
    {{2,2},{1,2},{2,1},{1,1}}, {{0,2},{1,2},{0,1},{1,1}}, {{2,0},{1,0},{2,1},{1,1}}, {{0,0},{1,0},{0,1},{1,1}},
    {{2,2},{3,2},{2,1},{3,1}}, {{0,2},{3,2},{0,1},{3,1}}, {{2,0},{3,0},{2,1},{3,1}}, {{0,0},{3,0},{0,1},{3,1}},
    {{2,2},{1,2},{2,3},{1,3}}, {{0,2},{1,2},{0,3},{1,3}}, {{2,0},{1,0},{2,3},{1,3}}, {{0,0},{1,0},{0,3},{1,3}},
    {{2,2},{3,2},{2,3},{3,3}}, {{0,2},{3,2},{0,3},{3,3}}, {{2,0},{3,0},{2,3},{3,3}}, {{0,0},{3,0},{0,3},{3,3}}
};

static void draw_normal_tile(RpgTexture *sheets[9], uint16_t tile_id, float dx, float dy) {
    int set_num = 0;
    if (tile_id >= TILE_ID_A5 && tile_id < TILE_ID_A1) {
        set_num = 4;
    } else {
        set_num = 5 + (tile_id / 256);
    }
    if (set_num < 0 || set_num >= 9 || !sheets[set_num]) return;
    int sx = ((tile_id / 128) % 2 * 8 + (tile_id % 8)) * 48;
    int sy = ((tile_id % 256) / 8 % 16) * 48;
    rpg_gfx_draw_tex(sheets[set_num], sx, sy, 48, 48, dx, dy, 48.0f, 48.0f, 255);
}

static void draw_autotile(RpgTexture *sheets[9], uint16_t tile_id, float dx, float dy, int anim_frame) {
    int kind = (tile_id - TILE_ID_A1) / 48;
    int shape = (tile_id - TILE_ID_A1) % 48;
    int tx = kind % 8;
    int ty = kind / 8;
    int set_num = 0;
    int bx = 0, by = 0;
    bool is_wall = false;

    if (tile_id >= TILE_ID_A1 && tile_id < TILE_ID_A2) {
        set_num = 0;
        int af = anim_frame % 4;
        if (af == 3) af = 1;
        if (kind == 0) { bx = af * 2; by = 0; }
        else if (kind == 1) { bx = af * 2; by = 3; }
        else if (kind == 2) { bx = 6; by = 0; }
        else if (kind == 3) { bx = 6; by = 3; }
        else {
            bx = (tx / 4) * 8;
            by = ty * 6 + ((tx / 2) % 2) * 3;
            if (kind % 2 == 0) bx += af * 2;
        }
    } else if (tile_id >= TILE_ID_A2 && tile_id < TILE_ID_A3) {
        set_num = 1;
        bx = tx * 2;
        by = (ty - 2) * 3;
    } else if (tile_id >= TILE_ID_A3 && tile_id < TILE_ID_A4) {
        set_num = 2;
        bx = tx * 2;
        by = (ty - 6) * 2;
        is_wall = true;
    } else if (tile_id >= TILE_ID_A4 && tile_id < TILE_ID_MAX) {
        set_num = 3;
        bx = tx * 2;
        by = (int)floorf((float)(ty - 10) * 2.5f + ((ty % 2 == 1) ? 0.5f : 0.0f));
        if (ty % 2 == 1) is_wall = true;
    } else {
        return;
    }

    if (!sheets[set_num]) return;
    const uint8_t (*tbl)[2] = is_wall ? WALL_TABLE[shape & 15] : FLOOR_TABLE[shape < 48 ? shape : 0];
    for (int q = 0; q < 4; ++q) {
        int qsx = (bx * 2 + tbl[q][0]) * 24;
        int qsy = (by * 2 + tbl[q][1]) * 24;
        float qdx = dx + (float)((q % 2) * 24);
        float qdy = dy + (float)((q / 2) * 24);
        rpg_gfx_draw_tex(sheets[set_num], qsx, qsy, 24, 24, qdx, qdy, 24.0f, 24.0f, 255);
    }
}

static bool is_higher_tile(const RpgTilesetData *ts, uint16_t tile_id) {
    if (!ts || !ts->flags || tile_id >= ts->flags_count) return false;
    return (ts->flags[tile_id] & 0x10) != 0;
}

static void draw_character(const char *char_name, int char_index, int direction, int pattern,
                           float screen_x, float screen_y, bool transparent,
                           uint8_t opacity, int blend_mode, int jump_peak, int jump_count) {
    if (transparent || opacity == 0 || !char_name || !char_name[0]) return;
    RpgTexture *tex = rpg_image_load_character(char_name);
    if (!tex || !tex->tex) return;

    /* Check $ prefix (single big character sheet: 3x4 frames) vs standard 8-char sheet (12x8 frames) */
    bool is_big = (char_name[0] == '$' || (char_name[0] == '!' && char_name[1] == '$'));
    int pw = is_big ? (tex->w / 3) : (tex->w / 12);
    int ph = is_big ? (tex->h / 4) : (tex->h / 8);
    if (pw <= 0 || ph <= 0) return;

    int pat = (pattern == 3) ? 1 : (pattern % 3);
    int row = (direction - 2) / 2;
    if (row < 0) row = 0;
    if (row > 3) row = 3;

    int block_x = is_big ? 0 : ((char_index % 4) * 3);
    int block_y = is_big ? 0 : ((char_index / 4) * 4);

    int sx = (block_x + pat) * pw;
    int sy = (block_y + row) * ph;

    /* Jump arc height (RPG Maker MV jumpHeight formula) */
    float jump_h = 0.0f;
    if (jump_count > 0 && jump_peak > 0) {
        int d = jump_count - jump_peak;
        jump_h = (float)(jump_peak * jump_peak - d * d) * 0.5f;
    }

    /* RPG Maker MV anchors character sprites at bottom-center (0.5, 1.0) with 6px shift unless '!' */
    float shift_y = (char_name[0] == '!' || (char_name[0] == '$' && char_name[1] == '!')) ? 0.0f : 6.0f;
    float dx = screen_x - (float)pw * 0.5f;
    float dy = screen_y - (float)ph - shift_y - jump_h;
    rpg_gfx_draw_tex_blend(tex, sx, sy, pw, ph, dx, dy, (float)pw, (float)ph, opacity, blend_mode);
}

void rpg_spriteset_map_render(const RpgGame *g) {
    if (!g->map) return;
    const RpgMapData *m = g->map;
    const RpgTilesetData *ts = (m->tileset_id > 0 && m->tileset_id < g->db.tileset_count)
                              ? &g->db.tilesets[m->tileset_id] : NULL;
    float shake_x = g->shake_x;

    /* 0. Parallax background */
    if (m->parallax_name[0]) {
        RpgTexture *px = rpg_image_load_parallax(m->parallax_name);
        if (px && px->tex && px->w > 0 && px->h > 0) {
            float ox = fmodf(g->parallax_x * 24.0f, (float)px->w);
            float oy = fmodf(g->parallax_y * 24.0f, (float)px->h);
            if (ox < 0.0f) ox += (float)px->w;
            if (oy < 0.0f) oy += (float)px->h;
            for (float py = -oy; py < RPG_SCREEN_H; py += (float)px->h) {
                for (float pxx = -ox; pxx < RPG_SCREEN_W; pxx += (float)px->w) {
                    rpg_gfx_draw_tex(px, 0, 0, px->w, px->h, pxx + shake_x, py, (float)px->w, (float)px->h, 255);
                }
            }
        }
    }

    /* Resolve tileset textures (cached in GPU pool — O(1) after first frame!) */
    RpgTexture *sheets[9] = {0};
    if (ts) {
        for (int i = 0; i < 9; ++i) {
            if (ts->names[i][0]) {
                sheets[i] = rpg_image_load_tileset(ts->names[i]);
            }
        }
    }

    int start_x = (int)floorf(g->display_x);
    int start_y = (int)floorf(g->display_y);
    int end_x = start_x + (RPG_SCREEN_W / 48) + 2;
    int end_y = start_y + (RPG_SCREEN_H / 48) + 2;
    if (start_x < 0) start_x = 0;
    if (start_y < 0) start_y = 0;
    if (end_x > m->width) end_x = m->width;
    if (end_y > m->height) end_y = m->height;

    int w = m->width, h = m->height;

    /* 1. Lower tile layers (layers 0..3 where not overhead star tile) */
    for (int y = start_y; y < end_y; ++y) {
        float dy = ((float)y - g->display_y) * 48.0f;
        for (int x = start_x; x < end_x; ++x) {
            float dx = ((float)x - g->display_x) * 48.0f + shake_x;
            for (int z = 0; z < 4; ++z) {
                uint16_t tid = m->tiles[(z * h + y) * w + x];
                if (tid == 0 || is_higher_tile(ts, tid)) continue;
                if (tid >= TILE_ID_A1) draw_autotile(sheets, tid, dx, dy, g->tile_anim_frame);
                else draw_normal_tile(sheets, tid, dx, dy);
            }
        }
    }

    /* 2. Below-player events (priority 0) */
    for (int i = 1; i <= m->max_event_id; ++i) {
        if (!m->events[i]) continue;
        const RpgEventState *es = &g->ev_states[i];
        if (es->active_page < 0 || es->erased || es->priority_type != 0) continue;
        if (es->real_x < g->display_x - 2.0f || es->real_x > g->display_x + 19.0f ||
            es->real_y < g->display_y - 2.0f || es->real_y > g->display_y + 15.0f) continue;
        float sx = (es->real_x - g->display_x) * 48.0f + 24.0f + shake_x;
        float sy = (es->real_y - g->display_y) * 48.0f + 48.0f;
        if (es->tile_id > 0) draw_normal_tile(sheets, (uint16_t)es->tile_id, sx - 24.0f, sy - 48.0f);
        else draw_character(es->char_name, es->char_index, es->direction, es->pattern, sx, sy,
                            es->transparent, es->opacity, es->blend_mode, es->jump_peak, es->jump_count);
    }

    /* 3. Same-priority events + Player (rough Y-sort: events above player, player, events below player) */
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            float psx = (g->player.real_x - g->display_x) * 48.0f + 24.0f + shake_x;
            float psy = (g->player.real_y - g->display_y) * 48.0f + 48.0f;
            draw_character(g->player.char_name, g->player.char_index, g->player.direction,
                           g->player.pattern, psx, psy, g->player.transparent,
                           g->player.opacity, g->player.blend_mode, g->player.jump_peak, g->player.jump_count);
        }
        for (int i = 1; i <= m->max_event_id; ++i) {
            if (!m->events[i]) continue;
            const RpgEventState *es = &g->ev_states[i];
            if (es->active_page < 0 || es->erased || es->priority_type != 1) continue;
            if (es->real_x < g->display_x - 2.0f || es->real_x > g->display_x + 19.0f ||
                es->real_y < g->display_y - 2.0f || es->real_y > g->display_y + 15.0f) continue;
            bool below_player = (es->real_y > g->player.real_y);
            if ((pass == 0 && below_player) || (pass == 1 && !below_player)) continue;
            float sx = (es->real_x - g->display_x) * 48.0f + 24.0f + shake_x;
            float sy = (es->real_y - g->display_y) * 48.0f + 48.0f;
            if (es->tile_id > 0) draw_normal_tile(sheets, (uint16_t)es->tile_id, sx - 24.0f, sy - 48.0f);
            else draw_character(es->char_name, es->char_index, es->direction, es->pattern, sx, sy,
                                es->transparent, es->opacity, es->blend_mode, es->jump_peak, es->jump_count);
        }
    }

    /* 4. Upper overhead star tiles */
    for (int y = start_y; y < end_y; ++y) {
        float dy = ((float)y - g->display_y) * 48.0f;
        for (int x = start_x; x < end_x; ++x) {
            float dx = ((float)x - g->display_x) * 48.0f + shake_x;
            for (int z = 0; z < 4; ++z) {
                uint16_t tid = m->tiles[(z * h + y) * w + x];
                if (tid == 0 || !is_higher_tile(ts, tid)) continue;
                if (tid >= TILE_ID_A1) draw_autotile(sheets, tid, dx, dy, g->tile_anim_frame);
                else draw_normal_tile(sheets, tid, dx, dy);
            }
        }
    }

    /* 5. Above-player events (priority 2) */
    for (int i = 1; i <= m->max_event_id; ++i) {
        if (!m->events[i]) continue;
        const RpgEventState *es = &g->ev_states[i];
        if (es->active_page < 0 || es->erased || es->priority_type != 2) continue;
        if (es->real_x < g->display_x - 2.0f || es->real_x > g->display_x + 19.0f ||
            es->real_y < g->display_y - 2.0f || es->real_y > g->display_y + 15.0f) continue;
        float sx = (es->real_x - g->display_x) * 48.0f + 24.0f + shake_x;
        float sy = (es->real_y - g->display_y) * 48.0f + 48.0f;
        if (es->tile_id > 0) draw_normal_tile(sheets, (uint16_t)es->tile_id, sx - 24.0f, sy - 48.0f);
        else draw_character(es->char_name, es->char_index, es->direction, es->pattern, sx, sy,
                            es->transparent, es->opacity, es->blend_mode, es->jump_peak, es->jump_count);
    }

    /* 5b. Screen Tone (Tint Screen affects map/characters, NOT pictures) */
    if (g->tone[0] < -1.0f || g->tone[1] < -1.0f || g->tone[2] < -1.0f) {
        float avg = -(g->tone[0] + g->tone[1] + g->tone[2]) / 3.0f;
        if (avg > 255.0f) avg = 255.0f;
        if (avg > 1.0f) {
            rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 0, 0, 0, (uint8_t)avg);
        }
    }

    /* 6. Active Pictures (1..100, with additive/multiply blend modes!) */
    for (int i = 1; i <= RPG_MAX_PICTURES; ++i) {
        const RpgPicture *p = &g->pictures[i];
        if (!p->active || !p->name[0] || p->opacity <= 0.5f) continue;
        RpgTexture *pt = rpg_image_load_picture(p->name);
        if (!pt || !pt->tex) continue;
        float dw = (float)pt->w * p->scale_x;
        float dh = (float)pt->h * p->scale_y;
        float dx = (p->origin == 1 ? (p->x - dw * 0.5f) : p->x) + shake_x;
        float dy = p->origin == 1 ? (p->y - dh * 0.5f) : p->y;
        uint8_t a = p->opacity >= 255.0f ? 255 : (uint8_t)p->opacity;
        rpg_gfx_draw_tex_blend(pt, 0, 0, pt->w, pt->h, dx, dy, dw, dh, a, p->blend_mode);
    }

    /* 7. Screen Flash */
    if (g->flash_alpha > 1.0f) {
        uint8_t fa = g->flash_alpha >= 255.0f ? 255 : (uint8_t)g->flash_alpha;
        rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, g->flash_r, g->flash_g, g->flash_b, fa);
    }
}

void rpg_spriteset_battle_render(const RpgGame *g) {
    rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 12, 10, 14, 255);

    /* Battlebacks */
    if (g->map && g->map->battleback1_name[0]) {
        RpgTexture *b1 = rpg_image_load_battleback1(g->map->battleback1_name);
        if (b1) rpg_gfx_draw_tex(b1, 0, 0, b1->w, b1->h, 0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 255);
    }
    if (g->map && g->map->battleback2_name[0]) {
        RpgTexture *b2 = rpg_image_load_battleback2(g->map->battleback2_name);
        if (b2) rpg_gfx_draw_tex(b2, 0, 0, b2->w, b2->h, 0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 255);
    }

    /* Draw living troop members (multi-limb sprites!) */
    const RpgBattleState *b = &g->battle;
    for (int i = 0; i < b->enemy_count; ++i) {
        const RpgBattleEnemy *e = &b->enemies[i];
        if (!rpg_battle_enemy_alive(e)) continue;
        if (e->enemy_id <= 0 || e->enemy_id >= g->db.enemy_count) continue;
        const RpgEnemyData *ed = &g->db.enemies[e->enemy_id];
        if (!ed->battler_name[0]) continue;
        RpgTexture *et = rpg_image_load_enemy(ed->battler_name);
        if (!et || !et->tex) continue;
        /* MV enemy sprites are anchored at bottom-center (0.5, 1.0) */
        float dx = (float)e->x - (float)et->w * 0.5f;
        float dy = (float)e->y - (float)et->h;
        uint8_t alpha = (e->flash_timer > 0 && (e->flash_timer & 2)) ? 110 : 255;
        rpg_gfx_draw_tex(et, 0, 0, et->w, et->h, dx, dy, (float)et->w, (float)et->h, alpha);
    }

    /* Battle Pictures (e.g., coin flips, overlays) */
    for (int i = 1; i <= RPG_MAX_PICTURES; ++i) {
        const RpgPicture *p = &g->pictures[i];
        if (!p->active || !p->name[0] || p->opacity <= 0.5f) continue;
        RpgTexture *pt = rpg_image_load_picture(p->name);
        if (!pt || !pt->tex) continue;
        float dw = (float)pt->w * p->scale_x;
        float dh = (float)pt->h * p->scale_y;
        float dx = p->origin == 1 ? (p->x - dw * 0.5f) : p->x;
        float dy = p->origin == 1 ? (p->y - dh * 0.5f) : p->y;
        uint8_t a = p->opacity >= 255.0f ? 255 : (uint8_t)p->opacity;
        rpg_gfx_draw_tex_blend(pt, 0, 0, pt->w, pt->h, dx, dy, dw, dh, a, p->blend_mode);
    }
}
