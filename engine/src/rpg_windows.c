#include "rpg_windows.h"

#include <stdio.h>
#include <string.h>

static bool any_save_exists(void) {
    for (int i = 1; i <= RPG_SAVE_SLOTS; ++i) {
        if (rpg_save_exists(i)) return true;
    }
    return false;
}

static void draw_gauge(float x, float y, float w, float h, int cur, int max_v,
                       uint8_t r, uint8_t g, uint8_t b) {
    rpg_gfx_fill_rect(x, y, w, h, 25, 22, 28, 220);
    if (max_v > 0 && cur > 0) {
        float ratio = (float)cur / (float)max_v;
        if (ratio > 1.0f) ratio = 1.0f;
        rpg_gfx_fill_rect(x + 1.0f, y + 1.0f, (w - 2.0f) * ratio, h - 2.0f, r, g, b, 235);
    }
}

static void draw_help_text(const char *desc) {
    rpg_gfx_draw_window(0.0f, 0.0f, RPG_SCREEN_W, 88.0f, 225);
    if (!desc || !desc[0]) return;
    char line1[128] = {0}, line2[128] = {0};
    const char *nl = strchr(desc, '\n');
    if (nl) {
        size_t l1 = (size_t)(nl - desc);
        if (l1 >= sizeof(line1)) l1 = sizeof(line1) - 1;
        memcpy(line1, desc, l1);
        snprintf(line2, sizeof(line2), "%s", nl + 1);
    } else {
        snprintf(line1, sizeof(line1), "%s", desc);
    }
    rpg_gfx_draw_text(line1, 20.0f, 16.0f, 235, 230, 220, 255);
    if (line2[0]) rpg_gfx_draw_text(line2, 20.0f, 48.0f, 210, 205, 195, 255);
}

void rpg_window_title_command_draw(const RpgGame *g) {
    float wx = (RPG_SCREEN_W - 240.0f) * 0.5f;
    float wy = 420.0f;
    bool has_save = any_save_exists();
    rpg_gfx_draw_window(wx, wy, 240.0f, 112.0f, 200);
    rpg_gfx_draw_cursor(wx + 16.0f, wy + 18.0f + (float)g->title_cursor * 38.0f, 208.0f, 36.0f, 180);
    rpg_gfx_draw_text("New Game", wx + 28.0f, wy + 22.0f, 255, 255, 255, 255);
    rpg_gfx_draw_text("Continue", wx + 28.0f, wy + 60.0f,
                      has_save ? 255 : 150, has_save ? 255 : 150, has_save ? 255 : 150,
                      has_save ? 255 : 180);
}

void rpg_window_name_draw(const RpgGame *g) {
    float wx = (RPG_SCREEN_W - 480.0f) * 0.5f;
    float wy = 180.0f;
    rpg_gfx_draw_window(wx, wy, 480.0f, 180.0f, 220);

    if (g->name_actor_id > 0 && g->name_actor_id < g->db.actor_count) {
        const RpgActorData *a = &g->db.actors[g->name_actor_id];
        if (a->face_name[0]) {
            RpgTexture *ft = rpg_image_load_face(a->face_name);
            if (ft) {
                int sx = (a->face_index % 4) * 144;
                int sy = (a->face_index / 4) * 144;
                rpg_gfx_draw_tex(ft, sx, sy, 144, 144, wx + 18.0f, wy + 18.0f, 144.0f, 144.0f, 255);
            }
        }
    }

    rpg_gfx_draw_text("Character Name:", wx + 180.0f, wy + 34.0f, 200, 190, 180, 255);
    rpg_gfx_draw_text(g->name_buf, wx + 180.0f, wy + 72.0f, 255, 255, 255, 255);
    rpg_gfx_draw_text("Press Cross / Enter to confirm", wx + 180.0f, wy + 124.0f, 170, 170, 170, 255);
}

void rpg_window_message_draw(const RpgGame *g) {
    const RpgMessageState *m = &g->msg;
    if (!m->active) return;

    float msg_h = 176.0f;
    float msg_y = (m->position == 0) ? 0.0f : (m->position == 1 ? (RPG_SCREEN_H - msg_h) * 0.5f : (RPG_SCREEN_H - msg_h));

    if (m->line_count > 0) {
        if (m->background == 0) {
            rpg_gfx_draw_window(0.0f, msg_y, RPG_SCREEN_W, msg_h, 210);
        } else if (m->background == 1) {
            rpg_gfx_fill_rect(0.0f, msg_y, RPG_SCREEN_W, msg_h, 0, 0, 0, 150);
        }

        float text_x = 24.0f;
        if (m->face_name[0]) {
            RpgTexture *ft = rpg_image_load_face(m->face_name);
            if (ft) {
                int sx = (m->face_index % 4) * 144;
                int sy = (m->face_index / 4) * 144;
                rpg_gfx_draw_tex(ft, sx, sy, 144, 144, 18.0f, msg_y + 16.0f, 144.0f, 144.0f, 255);
            }
            text_x = 180.0f;
        }

        for (int i = 0; i < m->line_count; ++i) {
            rpg_gfx_draw_text(m->lines[i], text_x, msg_y + 20.0f + (float)i * 34.0f, 255, 255, 255, 255);
        }
    }

    if (m->has_choices && m->choice_count > 0) {
        float cw = 280.0f;
        for (int i = 0; i < m->choice_count; ++i) {
            float tw = rpg_gfx_measure_text(m->choices[i]) + 48.0f;
            if (tw > cw) cw = tw;
        }
        if (cw > RPG_SCREEN_W - 40.0f) cw = RPG_SCREEN_W - 40.0f;
        float ch = (float)m->choice_count * 36.0f + 32.0f;
        float cx = RPG_SCREEN_W - cw - 12.0f;
        float cy = (m->line_count > 0 && m->position == 2) ? (msg_y - ch - 6.0f) : ((RPG_SCREEN_H - ch) * 0.5f);
        if (cy < 8.0f) cy = 8.0f;

        rpg_gfx_draw_window(cx, cy, cw, ch, 220);
        rpg_gfx_draw_cursor(cx + 14.0f, cy + 16.0f + (float)m->choice_index * 36.0f, cw - 28.0f, 34.0f, 190);
        for (int i = 0; i < m->choice_count; ++i) {
            rpg_gfx_draw_text(m->choices[i], cx + 24.0f, cy + 18.0f + (float)i * 36.0f, 255, 255, 255, 255);
        }
    }
}

void rpg_window_gab_draw(const RpgGame *g) {
    if (g->gab_timer <= 0 || !g->gab_text[0]) return;
    uint8_t a = (g->gab_timer < 20) ? (uint8_t)(g->gab_timer * 10) : 200;
    uint8_t ta = (g->gab_timer < 20) ? (uint8_t)(g->gab_timer * 12) : 255;
    rpg_gfx_fill_rect(0.0f, 34.0f, RPG_SCREEN_W, 44.0f, 0, 0, 0, a);
    rpg_gfx_draw_text(g->gab_text, 24.0f, 44.0f, 235, 225, 200, ta);
}

void rpg_window_hud_draw(const RpgGame *g, float current_fps) {
    char hud[64];
    if (g->scene == RPG_SCENE_MAP && g->map) {
        snprintf(hud, sizeof(hud), "C-Engine | Map%03d | %.0f FPS", g->map->id, current_fps);
    } else {
        snprintf(hud, sizeof(hud), "C-Engine | %.0f FPS", current_fps);
    }
    rpg_gfx_draw_text(hud, RPG_SCREEN_W - rpg_gfx_measure_text(hud) - 10.0f, 6.0f, 220, 220, 140, 220);
}

/* ============================================================================
 * Menu, Item, Skill, Equip, Save/Load Windows
 * ============================================================================ */

void rpg_window_menu_draw(const RpgGame *g) {
    rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 0, 0, 0, 150);

    static const char *CMDS[6] = { "Item", "Skill", "Equip", "Save", "Load", "Title" };
    rpg_gfx_draw_window(0.0f, 0.0f, 220.0f, 268.0f, 230);
    rpg_gfx_draw_cursor(14.0f, 16.0f + (float)g->menu_cursor * 38.0f, 192.0f, 36.0f, 190);
    for (int i = 0; i < 6; ++i) {
        rpg_gfx_draw_text(CMDS[i], 28.0f, 20.0f + (float)i * 38.0f, 255, 255, 255, 255);
    }

    /* Silver Coins / Gold box */
    rpg_gfx_draw_window(0.0f, RPG_SCREEN_H - 72.0f, 220.0f, 72.0f, 230);
    char gbuf[48];
    snprintf(gbuf, sizeof(gbuf), "Coins: %d", g->gold);
    rpg_gfx_draw_text(gbuf, 22.0f, RPG_SCREEN_H - 48.0f, 240, 220, 140, 255);

    /* Party Status panel */
    rpg_gfx_draw_window(220.0f, 0.0f, RPG_SCREEN_W - 220.0f, RPG_SCREEN_H, 230);
    for (int i = 0; i < g->party_count && i < 4; ++i) {
        int aid = g->party[i];
        if (aid <= 0 || aid >= RPG_MAX_ACTORS) continue;
        const RpgActorState *a = &g->actors[aid];
        float ry = 18.0f + (float)i * 146.0f;

        if (a->face_name[0]) {
            RpgTexture *ft = rpg_image_load_face(a->face_name);
            if (ft) {
                int sx = (a->face_index % 4) * 144;
                int sy = (a->face_index / 4) * 144;
                rpg_gfx_draw_tex(ft, sx, sy, 144, 144, 240.0f, ry, 128.0f, 128.0f, 255);
            }
        }

        const char *cls = (a->class_id > 0 && a->class_id < g->db.class_count) ? g->db.classes[a->class_id].name : "";
        rpg_gfx_draw_text(a->name, 384.0f, ry + 6.0f, 255, 255, 255, 255);
        rpg_gfx_draw_text(cls, 570.0f, ry + 6.0f, 190, 180, 170, 255);

        int mhp = rpg_actor_param(g, aid, 0);
        int mmp = rpg_actor_param(g, aid, 1);
        char buf[64];
        snprintf(buf, sizeof(buf), "%s  %d / %d", g->db.sys.hp_name, a->hp, mhp);
        rpg_gfx_draw_text(buf, 384.0f, ry + 40.0f, 230, 150, 150, 255);
        draw_gauge(384.0f, ry + 68.0f, 260.0f, 10.0f, a->hp, mhp, 185, 50, 50);

        snprintf(buf, sizeof(buf), "%s  %d / %d", g->db.sys.mp_name, a->mp, mmp);
        rpg_gfx_draw_text(buf, 384.0f, ry + 84.0f, 160, 185, 235, 255);
        draw_gauge(384.0f, ry + 112.0f, 260.0f, 10.0f, a->mp, mmp, 70, 120, 200);

        /* Active state icons */
        float ix = 660.0f;
        for (int s = 1; s < g->db.state_count && s < RPG_MAX_STATES && ix < RPG_SCREEN_W - 44.0f; ++s) {
            if (a->states[s] && g->db.states[s].icon_index > 0) {
                rpg_gfx_draw_icon(g->db.states[s].icon_index, ix, ry + 42.0f);
                ix += 34.0f;
            }
        }
    }
}

void rpg_window_item_draw(const RpgGame *g) {
    rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 0, 0, 0, 170);

    int ids[RPG_MAX_ITEMS];
    int count = 0;
    for (int i = 1; i < g->db.item_count && i < RPG_MAX_ITEMS; ++i) {
        if (g->items[i] > 0 && g->db.items[i].name[0]) ids[count++] = i;
    }

    const char *desc = (count > 0 && g->menu_list_cursor < count) ? g->db.items[ids[g->menu_list_cursor]].description : "No items in inventory.";
    draw_help_text(desc);

    rpg_gfx_draw_window(0.0f, 88.0f, RPG_SCREEN_W, RPG_SCREEN_H - 88.0f, 230);
    int visible = 12;
    for (int row = 0; row < visible && (g->menu_list_scroll + row) < count; ++row) {
        int idx = g->menu_list_scroll + row;
        int iid = ids[idx];
        const RpgItemData *it = &g->db.items[iid];
        float ry = 108.0f + (float)row * 40.0f;
        if (idx == g->menu_list_cursor) {
            rpg_gfx_draw_cursor(18.0f, ry - 4.0f, RPG_SCREEN_W - 36.0f, 38.0f, 190);
        }
        if (it->icon_index > 0) rpg_gfx_draw_icon(it->icon_index, 28.0f, ry - 1.0f);
        bool usable = (it->occasion == 0 || it->occasion == 2);
        uint8_t c = usable ? 255 : 165;
        rpg_gfx_draw_text(it->name, 68.0f, ry + 2.0f, c, c, c, 255);
        char qty[24];
        snprintf(qty, sizeof(qty), "x%d", (int)g->items[iid]);
        rpg_gfx_draw_text(qty, RPG_SCREEN_W - 96.0f, ry + 2.0f, 220, 210, 170, 255);
    }

    if (g->menu_sub_mode == 1 && g->party_count > 0) {
        float pw = 360.0f, ph = 64.0f + (float)g->party_count * 44.0f;
        float px = (RPG_SCREEN_W - pw) * 0.5f, py = (RPG_SCREEN_H - ph) * 0.5f;
        rpg_gfx_draw_window(px, py, pw, ph, 245);
        rpg_gfx_draw_text("Use on whom?", px + 22.0f, py + 16.0f, 220, 200, 160, 255);
        rpg_gfx_draw_cursor(px + 16.0f, py + 48.0f + (float)g->menu_target_idx * 42.0f, pw - 32.0f, 38.0f, 200);
        for (int i = 0; i < g->party_count; ++i) {
            int aid = g->party[i];
            if (aid <= 0 || aid >= RPG_MAX_ACTORS) continue;
            char line[96];
            snprintf(line, sizeof(line), "%s  (%d/%d)", g->actors[aid].name, g->actors[aid].hp, rpg_actor_param(g, aid, 0));
            rpg_gfx_draw_text(line, px + 26.0f, py + 52.0f + (float)i * 42.0f, 255, 255, 255, 255);
        }
    }
}

void rpg_window_skill_draw(const RpgGame *g) {
    rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 0, 0, 0, 170);
    int aid = (g->party_count > 0 && g->menu_actor_idx < g->party_count) ? g->party[g->menu_actor_idx] : 1;
    const RpgActorState *a = (aid > 0 && aid < RPG_MAX_ACTORS) ? &g->actors[aid] : NULL;

    const char *desc = "No skills learned.";
    if (a && a->skill_count > 0 && g->menu_list_cursor < a->skill_count) {
        int skid = a->skills[g->menu_list_cursor];
        if (skid > 0 && skid < g->db.skill_count) desc = g->db.skills[skid].description;
    }
    draw_help_text(desc);

    rpg_gfx_draw_window(0.0f, 88.0f, RPG_SCREEN_W, 64.0f, 230);
    if (a) {
        char hdr[128];
        snprintf(hdr, sizeof(hdr), "%s  |  %s: %d/%d   (Left/Right: Switch Actor)",
                 a->name, g->db.sys.mp_name, a->mp, rpg_actor_param(g, aid, 1));
        rpg_gfx_draw_text(hdr, 24.0f, 108.0f, 240, 225, 195, 255);
    }

    rpg_gfx_draw_window(0.0f, 152.0f, RPG_SCREEN_W, RPG_SCREEN_H - 152.0f, 230);
    if (!a) return;
    int visible = 10;
    for (int row = 0; row < visible && (g->menu_list_scroll + row) < a->skill_count; ++row) {
        int idx = g->menu_list_scroll + row;
        int skid = a->skills[idx];
        if (skid <= 0 || skid >= g->db.skill_count) continue;
        const RpgSkillData *sk = &g->db.skills[skid];
        float ry = 172.0f + (float)row * 42.0f;
        if (idx == g->menu_list_cursor) {
            rpg_gfx_draw_cursor(18.0f, ry - 4.0f, RPG_SCREEN_W - 36.0f, 38.0f, 190);
        }
        if (sk->icon_index > 0) rpg_gfx_draw_icon(sk->icon_index, 28.0f, ry - 1.0f);
        bool usable = (sk->occasion == 0 || sk->occasion == 2) && a->mp >= sk->mp_cost;
        uint8_t c = usable ? 255 : 155;
        rpg_gfx_draw_text(sk->name, 68.0f, ry + 2.0f, c, c, c, 255);
        if (sk->mp_cost > 0) {
            char mc[48];
            snprintf(mc, sizeof(mc), "%d %s", sk->mp_cost, g->db.sys.mp_name);
            rpg_gfx_draw_text(mc, RPG_SCREEN_W - 140.0f, ry + 2.0f, 140, 180, 240, 255);
        }
    }
}

void rpg_window_equip_draw(const RpgGame *g) {
    rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 0, 0, 0, 170);
    int aid = (g->party_count > 0 && g->menu_actor_idx < g->party_count) ? g->party[g->menu_actor_idx] : 1;
    const RpgActorState *a = (aid > 0 && aid < RPG_MAX_ACTORS) ? &g->actors[aid] : NULL;

    const char *desc = "Select an equipment slot.";
    if (a && g->menu_sub_mode == 0 && g->menu_list_cursor >= 0 && g->menu_list_cursor < 5) {
        int eid = a->equips[g->menu_list_cursor];
        if (g->menu_list_cursor == 0 && eid > 0 && eid < g->db.weapon_count) desc = g->db.weapons[eid].description;
        else if (g->menu_list_cursor > 0 && eid > 0 && eid < g->db.armor_count) desc = g->db.armors[eid].description;
    }
    draw_help_text(desc);

    /* Left: Actor Stats */
    rpg_gfx_draw_window(0.0f, 88.0f, 280.0f, RPG_SCREEN_H - 88.0f, 230);
    if (a) {
        rpg_gfx_draw_text(a->name, 22.0f, 108.0f, 255, 255, 255, 255);
        static const char *PNAMES[6] = { "ATK", "DEF", "MAT", "MDF", "AGI", "LUK" };
        for (int p = 0; p < 6; ++p) {
            char line[48];
            snprintf(line, sizeof(line), "%s:  %d", PNAMES[p], rpg_actor_param(g, aid, p + 2));
            rpg_gfx_draw_text(line, 24.0f, 158.0f + (float)p * 38.0f, 220, 215, 205, 255);
        }
        rpg_gfx_draw_text("Left/Right: Actor", 22.0f, RPG_SCREEN_H - 46.0f, 160, 160, 160, 255);
    }

    /* Right Top: 5 Equip Slots */
    rpg_gfx_draw_window(280.0f, 88.0f, RPG_SCREEN_W - 280.0f, 244.0f, 230);
    if (a) {
        if (g->menu_sub_mode == 0) {
            rpg_gfx_draw_cursor(296.0f, 106.0f + (float)g->menu_list_cursor * 42.0f, RPG_SCREEN_W - 312.0f, 38.0f, 190);
        }
        for (int s = 0; s < 5; ++s) {
            float ry = 110.0f + (float)s * 42.0f;
            const char *sname = g->db.sys.equip_types[s + 1][0] ? g->db.sys.equip_types[s + 1] : "Slot";
            rpg_gfx_draw_text(sname, 306.0f, ry, 180, 175, 165, 255);
            int eid = a->equips[s];
            const char *ename = "---";
            int icon = 0;
            if (s == 0 && eid > 0 && eid < g->db.weapon_count) { ename = g->db.weapons[eid].name; icon = g->db.weapons[eid].icon_index; }
            else if (s > 0 && eid > 0 && eid < g->db.armor_count) { ename = g->db.armors[eid].name; icon = g->db.armors[eid].icon_index; }
            if (icon > 0) rpg_gfx_draw_icon(icon, 446.0f, ry - 3.0f);
            rpg_gfx_draw_text(ename, 484.0f, ry, 255, 255, 255, 255);
        }
    }

    /* Right Bottom: Matching Owned Gear */
    rpg_gfx_draw_window(280.0f, 332.0f, RPG_SCREEN_W - 280.0f, RPG_SCREEN_H - 332.0f, 230);
    int slot = g->menu_list_cursor;
    int cand[128];
    int ccount = 0;
    cand[ccount++] = 0; /* Remove */
    if (slot == 0) {
        for (int i = 1; i < g->db.weapon_count && i < RPG_MAX_WEAPONS; ++i) {
            if (g->weapons[i] > 0) cand[ccount++] = i;
        }
    } else {
        for (int i = 1; i < g->db.armor_count && i < RPG_MAX_ARMORS; ++i) {
            if (g->armors[i] > 0 && g->db.armors[i].etype_id == slot + 1) cand[ccount++] = i;
        }
    }

    int visible = 6;
    int start = (g->menu_target_idx >= visible) ? (g->menu_target_idx - visible + 1) : 0;
    for (int row = 0; row < visible && (start + row) < ccount; ++row) {
        int idx = start + row;
        int eid = cand[idx];
        float ry = 352.0f + (float)row * 40.0f;
        if (g->menu_sub_mode == 1 && idx == g->menu_target_idx) {
            rpg_gfx_draw_cursor(296.0f, ry - 4.0f, RPG_SCREEN_W - 312.0f, 36.0f, 195);
        }
        if (eid == 0) {
            rpg_gfx_draw_text("(Unequip)", 312.0f, ry, 190, 170, 170, 255);
        } else {
            const RpgEquipData *eq = (slot == 0) ? &g->db.weapons[eid] : &g->db.armors[eid];
            if (eq->icon_index > 0) rpg_gfx_draw_icon(eq->icon_index, 306.0f, ry - 3.0f);
            rpg_gfx_draw_text(eq->name, 344.0f, ry, 255, 255, 255, 255);
            char qty[24];
            snprintf(qty, sizeof(qty), "x%d", (int)(slot == 0 ? g->weapons[eid] : g->armors[eid]));
            rpg_gfx_draw_text(qty, RPG_SCREEN_W - 86.0f, ry, 210, 200, 165, 255);
        }
    }
}

void rpg_window_savefile_draw(const RpgGame *g, bool is_save) {
    rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 10, 8, 12, 215);
    draw_help_text(is_save ? "Save to which file?" : "Load which file?");
    rpg_gfx_draw_window(0.0f, 88.0f, RPG_SCREEN_W, RPG_SCREEN_H - 88.0f, 230);

    for (int s = 0; s < RPG_SAVE_SLOTS; ++s) {
        float ry = 112.0f + (float)s * 82.0f;
        if (s == g->menu_list_cursor) {
            rpg_gfx_draw_cursor(20.0f, ry - 6.0f, RPG_SCREEN_W - 40.0f, 70.0f, 195);
        }
        char label[32], info[128];
        snprintf(label, sizeof(label), "File %d", s + 1);
        bool exists = rpg_game_save_slot_info(s + 1, info, sizeof(info));
        rpg_gfx_draw_text(label, 36.0f, ry + 4.0f, 235, 215, 165, 255);
        rpg_gfx_draw_text(info, 160.0f, ry + 4.0f, exists ? 255 : 150, exists ? 255 : 150, exists ? 255 : 150, 255);
    }
}

void rpg_window_battle_draw(const RpgGame *g) {
    const RpgBattleState *b = &g->battle;

    /* Top battle log bar */
    if (b->log_line[0]) {
        rpg_gfx_fill_rect(0.0f, 0.0f, RPG_SCREEN_W, 46.0f, 0, 0, 0, 185);
        rpg_gfx_draw_text(b->log_line, 20.0f, 10.0f, 245, 235, 210, 255);
    }

    /* Bottom Party Status bar (y=456..624) */
    float bar_y = RPG_SCREEN_H - 168.0f;
    rpg_gfx_draw_window(180.0f, bar_y, RPG_SCREEN_W - 180.0f, 168.0f, 220);
    for (int i = 0; i < g->party_count && i < 4; ++i) {
        int aid = g->party[i];
        if (aid <= 0 || aid >= RPG_MAX_ACTORS) continue;
        const RpgActorState *a = &g->actors[aid];
        float ry = bar_y + 16.0f + (float)i * 36.0f;
        bool active_turn = (b->phase == RPG_BPHASE_ACTOR_CMD && b->input_actor_idx == i);
        rpg_gfx_draw_text(a->name, 200.0f, ry, active_turn ? 255 : 210, active_turn ? 235 : 210, active_turn ? 140 : 210, 255);

        int mhp = rpg_actor_param(g, aid, 0);
        int mmp = rpg_actor_param(g, aid, 1);
        char hbuf[48], mbuf[48];
        snprintf(hbuf, sizeof(hbuf), "%s %d/%d", g->db.sys.hp_name, a->hp, mhp);
        snprintf(mbuf, sizeof(mbuf), "%s %d/%d", g->db.sys.mp_name, a->mp, mmp);
        rpg_gfx_draw_text(hbuf, 390.0f, ry, a->hp > 0 ? 235 : 150, a->hp > 0 ? 150 : 60, a->hp > 0 ? 150 : 60, 255);
        rpg_gfx_draw_text(mbuf, 590.0f, ry, 150, 185, 240, 255);
    }

    /* Left Actor Command Window */
    rpg_gfx_draw_window(0.0f, bar_y, 180.0f, 168.0f, 225);
    static const char *BCMDS[5] = { "Attack", "Skill", "Guard", "Item", "Run" };
    if (b->phase == RPG_BPHASE_ACTOR_CMD) {
        rpg_gfx_draw_cursor(12.0f, bar_y + 10.0f + (float)b->cmd_cursor * 30.0f, 156.0f, 28.0f, 195);
    }
    for (int i = 0; i < 5; ++i) {
        uint8_t c = (i == 4 && !b->can_escape) ? 130 : 255;
        rpg_gfx_draw_text(BCMDS[i], 24.0f, bar_y + 11.0f + (float)i * 30.0f, c, c, c, 255);
    }

    /* Limb / Enemy Target Selector */
    if (b->phase == RPG_BPHASE_TARGET_ENEMY) {
        int alive[12], ac = 0;
        for (int i = 0; i < b->enemy_count; ++i) {
            if (rpg_battle_enemy_alive(&b->enemies[i])) alive[ac++] = i;
        }
        float tw = 300.0f, th = 28.0f + (float)ac * 34.0f;
        if (th > 360.0f) th = 360.0f;
        float tx = RPG_SCREEN_W - tw - 16.0f, ty = 56.0f;
        rpg_gfx_draw_window(tx, ty, tw, th, 230);
        for (int k = 0; k < ac && k < 10; ++k) {
            int ei = alive[k];
            const RpgBattleEnemy *e = &b->enemies[ei];
            const char *ename = (e->enemy_id > 0 && e->enemy_id < g->db.enemy_count) ? g->db.enemies[e->enemy_id].name : "Enemy";
            float ry = ty + 14.0f + (float)k * 34.0f;
            if (ei == b->target_cursor) {
                rpg_gfx_draw_cursor(tx + 12.0f, ry - 2.0f, tw - 24.0f, 32.0f, 200);
            }
            rpg_gfx_draw_text(ename, tx + 22.0f, ry, 255, 255, 255, 255);
        }
    } else if (b->phase == RPG_BPHASE_SKILL) {
        int aid = g->party[b->input_actor_idx];
        const RpgActorState *a = (aid > 0 && aid < RPG_MAX_ACTORS) ? &g->actors[aid] : NULL;
        rpg_gfx_draw_window(180.0f, bar_y, RPG_SCREEN_W - 180.0f, 168.0f, 240);
        if (a) {
            int start = (b->list_cursor >= 4) ? (b->list_cursor - 3) : 0;
            for (int r = 0; r < 4 && (start + r) < a->skill_count; ++r) {
                int idx = start + r;
                int skid = a->skills[idx];
                const RpgSkillData *sk = (skid > 0 && skid < g->db.skill_count) ? &g->db.skills[skid] : NULL;
                float ry = bar_y + 16.0f + (float)r * 36.0f;
                if (idx == b->list_cursor) rpg_gfx_draw_cursor(194.0f, ry - 2.0f, RPG_SCREEN_W - 208.0f, 34.0f, 195);
                if (sk) {
                    if (sk->icon_index > 0) rpg_gfx_draw_icon(sk->icon_index, 202.0f, ry - 2.0f);
                    rpg_gfx_draw_text(sk->name, 240.0f, ry, 255, 255, 255, 255);
                }
            }
        }
    } else if (b->phase == RPG_BPHASE_ITEM) {
        int ids[RPG_MAX_ITEMS], count = 0;
        for (int i = 1; i < g->db.item_count && i < RPG_MAX_ITEMS; ++i) {
            if (g->items[i] > 0 && g->db.items[i].name[0]) ids[count++] = i;
        }
        rpg_gfx_draw_window(180.0f, bar_y, RPG_SCREEN_W - 180.0f, 168.0f, 240);
        int start = (b->list_cursor >= 4) ? (b->list_cursor - 3) : 0;
        for (int r = 0; r < 4 && (start + r) < count; ++r) {
            int idx = start + r;
            const RpgItemData *it = &g->db.items[ids[idx]];
            float ry = bar_y + 16.0f + (float)r * 36.0f;
            if (idx == b->list_cursor) rpg_gfx_draw_cursor(194.0f, ry - 2.0f, RPG_SCREEN_W - 208.0f, 34.0f, 195);
            if (it->icon_index > 0) rpg_gfx_draw_icon(it->icon_index, 202.0f, ry - 2.0f);
            rpg_gfx_draw_text(it->name, 240.0f, ry, 255, 255, 255, 255);
            char q[16];
            snprintf(q, sizeof(q), "x%d", (int)g->items[ids[idx]]);
            rpg_gfx_draw_text(q, RPG_SCREEN_W - 84.0f, ry, 220, 210, 170, 255);
        }
    }
}

void rpg_window_gameover_draw(const RpgGame *g) {
    (void)g;
    rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 0, 0, 0, 255);
    RpgTexture *go = rpg_image_load_system("GameOver");
    if (go && go->tex) {
        rpg_gfx_draw_tex(go, 0, 0, go->w, go->h, 0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 255);
    } else {
        rpg_gfx_draw_text_aligned("GAME OVER", 0.0f, 260.0f, RPG_SCREEN_W, 1, 200, 40, 40, 255);
    }
    rpg_gfx_draw_text_aligned("Press Cross / Enter to return to Title", 0.0f, 540.0f, RPG_SCREEN_W, 1, 200, 190, 180, 220);
}
