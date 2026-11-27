#include "rpg_scenes.h"
#include "rpg_sprites.h"
#include "rpg_windows.h"

#include <stdio.h>

/* ============================================================================
 * Scene_Title
 * ============================================================================ */

static bool has_any_save(void) {
    for (int i = 1; i <= RPG_SAVE_SLOTS; ++i) {
        if (rpg_save_exists(i)) return true;
    }
    return false;
}

static void update_scene_title(RpgGame *g, const RpgInput *in) {
    if (rpg_input_triggered(in, RPG_BTN_UP) || rpg_input_triggered(in, RPG_BTN_DOWN)) {
        g->title_cursor = (g->title_cursor == 0) ? 1 : 0;
    }
    if (rpg_input_triggered(in, RPG_BTN_OK)) {
        if (g->title_cursor == 0) {
            rpg_game_new_game(g);
        } else if (g->title_cursor == 1 && has_any_save()) {
            g->return_scene = RPG_SCENE_TITLE;
            g->menu_list_cursor = 0;
            g->scene = RPG_SCENE_LOAD;
        }
    }
}

static void render_scene_title(const RpgGame *g) {
    if (g->db.sys.title1_name[0]) {
        RpgTexture *t1 = rpg_image_load_title1(g->db.sys.title1_name);
        if (t1) rpg_gfx_draw_tex(t1, 0, 0, t1->w, t1->h, 0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 255);
    }
    if (g->db.sys.title2_name[0]) {
        RpgTexture *t2 = rpg_image_load_title2(g->db.sys.title2_name);
        if (t2) rpg_gfx_draw_tex(t2, 0, 0, t2->w, t2->h, 0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 255);
    }
    rpg_window_title_command_draw(g);
}

/* ============================================================================
 * Scene_Name
 * ============================================================================ */

static void update_scene_name(RpgGame *g, const RpgInput *in) {
    if (rpg_input_triggered(in, RPG_BTN_OK) || rpg_input_triggered(in, RPG_BTN_CANCEL)) {
        if (g->name_actor_id > 0 && g->name_actor_id < RPG_MAX_ACTORS) {
            snprintf(g->actors[g->name_actor_id].name, sizeof(g->actors[0].name), "%s", g->name_buf);
        }
        g->scene = RPG_SCENE_MAP;
    }
}

static void render_scene_name(const RpgGame *g) {
    rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 10, 8, 12, 255);
    rpg_window_name_draw(g);
}

/* ============================================================================
 * Scene_Menu / Item / Skill / Equip / Save / Load
 * ============================================================================ */

static void update_scene_menu(RpgGame *g, const RpgInput *in) {
    if (rpg_input_repeated(in, RPG_BTN_UP)) {
        g->menu_cursor = (g->menu_cursor + 5) % 6;
    } else if (rpg_input_repeated(in, RPG_BTN_DOWN)) {
        g->menu_cursor = (g->menu_cursor + 1) % 6;
    } else if (rpg_input_triggered(in, RPG_BTN_CANCEL) || rpg_input_triggered(in, RPG_BTN_MENU)) {
        g->scene = RPG_SCENE_MAP;
    } else if (rpg_input_triggered(in, RPG_BTN_OK)) {
        g->menu_list_cursor = 0;
        g->menu_list_scroll = 0;
        g->menu_sub_mode = 0;
        g->menu_target_idx = 0;
        g->menu_actor_idx = 0;
        switch (g->menu_cursor) {
            case 0: g->scene = RPG_SCENE_ITEM; break;
            case 1: g->scene = RPG_SCENE_SKILL; break;
            case 2: g->scene = RPG_SCENE_EQUIP; break;
            case 3: g->return_scene = RPG_SCENE_MENU; g->scene = RPG_SCENE_SAVE; break;
            case 4: g->return_scene = RPG_SCENE_MENU; g->scene = RPG_SCENE_LOAD; break;
            case 5: rpg_game_goto_title(g); break;
        }
    }
}

static void update_scene_item(RpgGame *g, const RpgInput *in) {
    int ids[RPG_MAX_ITEMS];
    int count = 0;
    for (int i = 1; i < g->db.item_count && i < RPG_MAX_ITEMS; ++i) {
        if (g->items[i] > 0 && g->db.items[i].name[0]) ids[count++] = i;
    }
    if (g->menu_list_cursor >= count) g->menu_list_cursor = count > 0 ? count - 1 : 0;

    if (g->menu_sub_mode == 1) {
        if (rpg_input_repeated(in, RPG_BTN_UP) && g->party_count > 0) {
            g->menu_target_idx = (g->menu_target_idx + g->party_count - 1) % g->party_count;
        } else if (rpg_input_repeated(in, RPG_BTN_DOWN) && g->party_count > 0) {
            g->menu_target_idx = (g->menu_target_idx + 1) % g->party_count;
        } else if (rpg_input_triggered(in, RPG_BTN_CANCEL)) {
            g->menu_sub_mode = 0;
        } else if (rpg_input_triggered(in, RPG_BTN_OK) && count > 0 && g->party_count > 0) {
            rpg_game_use_item(g, ids[g->menu_list_cursor], g->party[g->menu_target_idx]);
            g->menu_sub_mode = 0;
        }
        return;
    }

    if (rpg_input_triggered(in, RPG_BTN_CANCEL)) {
        g->scene = RPG_SCENE_MENU;
        return;
    }
    if (count == 0) return;

    if (rpg_input_repeated(in, RPG_BTN_UP)) {
        g->menu_list_cursor = (g->menu_list_cursor + count - 1) % count;
    } else if (rpg_input_repeated(in, RPG_BTN_DOWN)) {
        g->menu_list_cursor = (g->menu_list_cursor + 1) % count;
    } else if (rpg_input_triggered(in, RPG_BTN_OK)) {
        const RpgItemData *it = &g->db.items[ids[g->menu_list_cursor]];
        if (it->occasion == 0 || it->occasion == 2) {
            if (it->scope == 7 && g->party_count > 1) {
                g->menu_sub_mode = 1;
                g->menu_target_idx = 0;
            } else {
                int tid = g->party_count > 0 ? g->party[0] : 1;
                rpg_game_use_item(g, ids[g->menu_list_cursor], tid);
            }
        }
    }
    if (g->menu_list_cursor < g->menu_list_scroll) g->menu_list_scroll = g->menu_list_cursor;
    if (g->menu_list_cursor >= g->menu_list_scroll + 12) g->menu_list_scroll = g->menu_list_cursor - 11;
}

static void update_scene_skill(RpgGame *g, const RpgInput *in) {
    if (rpg_input_triggered(in, RPG_BTN_CANCEL)) { g->scene = RPG_SCENE_MENU; return; }
    if (g->party_count > 1) {
        if (rpg_input_triggered(in, RPG_BTN_LEFT)) {
            g->menu_actor_idx = (g->menu_actor_idx + g->party_count - 1) % g->party_count;
            g->menu_list_cursor = 0; g->menu_list_scroll = 0;
        } else if (rpg_input_triggered(in, RPG_BTN_RIGHT)) {
            g->menu_actor_idx = (g->menu_actor_idx + 1) % g->party_count;
            g->menu_list_cursor = 0; g->menu_list_scroll = 0;
        }
    }
    int aid = (g->party_count > 0 && g->menu_actor_idx < g->party_count) ? g->party[g->menu_actor_idx] : 1;
    if (aid <= 0 || aid >= RPG_MAX_ACTORS) return;
    int count = g->actors[aid].skill_count;
    if (count == 0) return;

    if (rpg_input_repeated(in, RPG_BTN_UP)) {
        g->menu_list_cursor = (g->menu_list_cursor + count - 1) % count;
    } else if (rpg_input_repeated(in, RPG_BTN_DOWN)) {
        g->menu_list_cursor = (g->menu_list_cursor + 1) % count;
    } else if (rpg_input_triggered(in, RPG_BTN_OK)) {
        rpg_game_use_skill(g, aid, g->actors[aid].skills[g->menu_list_cursor], aid);
    }
    if (g->menu_list_cursor < g->menu_list_scroll) g->menu_list_scroll = g->menu_list_cursor;
    if (g->menu_list_cursor >= g->menu_list_scroll + 10) g->menu_list_scroll = g->menu_list_cursor - 9;
}

static void update_scene_equip(RpgGame *g, const RpgInput *in) {
    int aid = (g->party_count > 0 && g->menu_actor_idx < g->party_count) ? g->party[g->menu_actor_idx] : 1;
    if (aid <= 0 || aid >= RPG_MAX_ACTORS) { g->scene = RPG_SCENE_MENU; return; }

    if (g->menu_sub_mode == 0) {
        if (rpg_input_triggered(in, RPG_BTN_CANCEL)) { g->scene = RPG_SCENE_MENU; return; }
        if (g->party_count > 1) {
            if (rpg_input_triggered(in, RPG_BTN_LEFT)) g->menu_actor_idx = (g->menu_actor_idx + g->party_count - 1) % g->party_count;
            else if (rpg_input_triggered(in, RPG_BTN_RIGHT)) g->menu_actor_idx = (g->menu_actor_idx + 1) % g->party_count;
        }
        if (rpg_input_repeated(in, RPG_BTN_UP)) g->menu_list_cursor = (g->menu_list_cursor + 4) % 5;
        else if (rpg_input_repeated(in, RPG_BTN_DOWN)) g->menu_list_cursor = (g->menu_list_cursor + 1) % 5;
        else if (rpg_input_triggered(in, RPG_BTN_OK)) {
            g->menu_sub_mode = 1;
            g->menu_target_idx = 0;
        }
    } else {
        int slot = g->menu_list_cursor;
        int cand[128];
        int ccount = 0;
        cand[ccount++] = 0;
        if (slot == 0) {
            for (int i = 1; i < g->db.weapon_count && i < RPG_MAX_WEAPONS; ++i)
                if (g->weapons[i] > 0) cand[ccount++] = i;
        } else {
            for (int i = 1; i < g->db.armor_count && i < RPG_MAX_ARMORS; ++i)
                if (g->armors[i] > 0 && g->db.armors[i].etype_id == slot + 1) cand[ccount++] = i;
        }
        if (rpg_input_triggered(in, RPG_BTN_CANCEL)) { g->menu_sub_mode = 0; return; }
        if (rpg_input_repeated(in, RPG_BTN_UP)) g->menu_target_idx = (g->menu_target_idx + ccount - 1) % ccount;
        else if (rpg_input_repeated(in, RPG_BTN_DOWN)) g->menu_target_idx = (g->menu_target_idx + 1) % ccount;
        else if (rpg_input_triggered(in, RPG_BTN_OK)) {
            rpg_actor_change_equip(g, aid, slot, cand[g->menu_target_idx]);
            g->menu_sub_mode = 0;
        }
    }
}

static void update_scene_savefile(RpgGame *g, const RpgInput *in, bool is_save) {
    if (rpg_input_repeated(in, RPG_BTN_UP)) {
        g->menu_list_cursor = (g->menu_list_cursor + RPG_SAVE_SLOTS - 1) % RPG_SAVE_SLOTS;
    } else if (rpg_input_repeated(in, RPG_BTN_DOWN)) {
        g->menu_list_cursor = (g->menu_list_cursor + 1) % RPG_SAVE_SLOTS;
    } else if (rpg_input_triggered(in, RPG_BTN_CANCEL)) {
        g->scene = g->return_scene;
    } else if (rpg_input_triggered(in, RPG_BTN_OK)) {
        int slot = g->menu_list_cursor + 1;
        if (is_save) {
            if (rpg_game_save_slot(g, slot)) {
                snprintf(g->gab_text, sizeof(g->gab_text), "Saved to File %d.", slot);
                g->gab_timer = 120;
            }
            g->scene = g->return_scene;
        } else {
            if (rpg_game_load_slot(g, slot)) {
                snprintf(g->gab_text, sizeof(g->gab_text), "Loaded File %d.", slot);
                g->gab_timer = 120;
            }
        }
    }
}

/* ============================================================================
 * Scene_Map
 * ============================================================================ */

static void update_message(RpgGame *g, const RpgInput *in) {
    if (!g->msg.active) return;
    if (g->msg.has_choices) {
        if (rpg_input_repeated(in, RPG_BTN_UP)) {
            g->msg.choice_index = (g->msg.choice_index + g->msg.choice_count - 1) % g->msg.choice_count;
        } else if (rpg_input_repeated(in, RPG_BTN_DOWN)) {
            g->msg.choice_index = (g->msg.choice_index + 1) % g->msg.choice_count;
        } else if (rpg_input_triggered(in, RPG_BTN_OK)) {
            g->msg.choice_result = g->msg.choice_index;
            g->msg.choice_done = true;
            g->msg.has_choices = false;
            g->msg.active = false;
        } else if (rpg_input_triggered(in, RPG_BTN_CANCEL) && g->msg.choice_cancel_type >= 0) {
            g->msg.choice_result = (g->msg.choice_cancel_type == 1) ? -2 : g->msg.choice_cancel_type;
            g->msg.choice_done = true;
            g->msg.has_choices = false;
            g->msg.active = false;
        }
    } else {
        if (rpg_input_triggered(in, RPG_BTN_OK) || rpg_input_triggered(in, RPG_BTN_CANCEL)) {
            g->msg.active = false;
            g->msg.line_count = 0;
        }
    }
}

static void update_scene_map(RpgGame *g, const RpgInput *in) {
    if (!g->map) return;

    if (g->transfer_pending && !g->msg.active) {
        rpg_game_load_map(g, g->transfer_map_id, g->transfer_x, g->transfer_y, g->transfer_dir);
        return;
    }

    if (g->map_needs_refresh) {
        rpg_game_refresh_map(g);
    }

    /* Open main menu on Menu/Cancel button when free */
    if (g->menu_enabled && !g->main_interp.active && !g->msg.active && !g->player.route.forcing) {
        if (rpg_input_triggered(in, RPG_BTN_MENU) || rpg_input_triggered(in, RPG_BTN_CANCEL)) {
            g->menu_cursor = 0;
            g->scene = RPG_SCENE_MENU;
            return;
        }
    }

    /* Tile animation ticker */
    g->tile_anim_count++;
    if (g->tile_anim_count >= 30) {
        g->tile_anim_count = 0;
        g->tile_anim_frame++;
    }

    update_message(g, in);
    rpg_game_update_screen(g);
    rpg_game_update_pictures(g);

    /* Check autorun events (trigger == 3) if main interpreter is idle */
    if (!g->main_interp.active && !g->msg.active) {
        for (int i = 1; i <= g->map->max_event_id; ++i) {
            RpgMapEventData *ed = g->map->events[i];
            if (!ed) continue;
            RpgEventState *es = &g->ev_states[i];
            if (es->active_page < 0 || es->erased) continue;
            const RpgEventPage *pg = &ed->pages[es->active_page];
            if (pg->trigger == 3 && pg->cmds && pg->cmd_count > 0) {
                rpg_interp_setup(&g->main_interp, pg->cmds, pg->cmd_count, ed->id);
                break;
            }
        }
    }

    /* Run main interpreter */
    if (g->main_interp.active) {
        rpg_interp_update(g, &g->main_interp, in);
    }

    /* Run parallel map events */
    for (int i = 1; i <= g->map->max_event_id; ++i) {
        if (!g->map->events[i]) continue;
        RpgEventState *es = &g->ev_states[i];
        if (es->parallel.active) {
            rpg_interp_update(g, &es->parallel, in);
            if (!es->parallel.active && es->active_page >= 0 && !es->erased) {
                const RpgEventPage *pg = &g->map->events[i]->pages[es->active_page];
                if (pg->trigger == 4 && pg->cmds && pg->cmd_count > 0) {
                    rpg_interp_setup(&es->parallel, pg->cmds, pg->cmd_count, es->id);
                }
            }
        }
    }

    /* Run active parallel common events */
    for (int i = 0; i < g->ce_interp_count; ++i) {
        if (g->ce_interps[i].active) {
            rpg_interp_update(g, &g->ce_interps[i], in);
            if (!g->ce_interps[i].active) {
                const RpgCommonEventData *ce = &g->db.common_events[i];
                if (ce->trigger == 2 && rpg_game_get_switch(g, ce->switch_id) && ce->cmds && ce->cmd_count > 0) {
                    rpg_interp_setup(&g->ce_interps[i], ce->cmds, ce->cmd_count, 0);
                }
            }
        }
    }

    rpg_game_update_events(g);
    rpg_game_update_player(g, in);
}

static void render_scene_map(const RpgGame *g) {
    rpg_spriteset_map_render(g);
    rpg_window_gab_draw(g);
    rpg_window_message_draw(g);
}

/* ============================================================================
 * SceneManager
 * ============================================================================ */

bool rpg_scene_init(RpgGame *g) {
    return rpg_game_init(g);
}

void rpg_scene_shutdown(RpgGame *g) {
    rpg_game_shutdown(g);
}

void rpg_scene_update(RpgGame *g, const RpgInput *in) {
    g->frame_count++;

    /* Screen fade */
    if (g->fade_opacity < g->fade_target) {
        g->fade_opacity += (float)g->fade_speed;
        if (g->fade_opacity > g->fade_target) g->fade_opacity = g->fade_target;
    } else if (g->fade_opacity > g->fade_target) {
        g->fade_opacity -= (float)g->fade_speed;
        if (g->fade_opacity < g->fade_target) g->fade_opacity = g->fade_target;
    }

    switch (g->scene) {
        case RPG_SCENE_TITLE: update_scene_title(g, in); break;
        case RPG_SCENE_NAME:  update_scene_name(g, in); break;
        case RPG_SCENE_MENU:  update_scene_menu(g, in); break;
        case RPG_SCENE_ITEM:  update_scene_item(g, in); break;
        case RPG_SCENE_SKILL: update_scene_skill(g, in); break;
        case RPG_SCENE_EQUIP: update_scene_equip(g, in); break;
        case RPG_SCENE_SAVE:  update_scene_savefile(g, in, true); break;
        case RPG_SCENE_LOAD:  update_scene_savefile(g, in, false); break;
        case RPG_SCENE_BATTLE:
            update_message(g, in);
            rpg_game_update_screen(g);
            rpg_game_update_pictures(g);
            rpg_battle_update(g, in);
            break;
        case RPG_SCENE_GAMEOVER:
            if (rpg_input_triggered(in, RPG_BTN_OK) || rpg_input_triggered(in, RPG_BTN_CANCEL)) {
                rpg_game_goto_title(g);
            }
            break;
        case RPG_SCENE_MAP:
        default:              update_scene_map(g, in); break;
    }
}

void rpg_scene_render(const RpgGame *g, float current_fps) {
    switch (g->scene) {
        case RPG_SCENE_TITLE:
            render_scene_title(g);
            break;
        case RPG_SCENE_NAME:
            render_scene_name(g);
            break;
        case RPG_SCENE_MENU:
            rpg_spriteset_map_render(g);
            rpg_window_menu_draw(g);
            break;
        case RPG_SCENE_ITEM:
            rpg_spriteset_map_render(g);
            rpg_window_item_draw(g);
            break;
        case RPG_SCENE_SKILL:
            rpg_spriteset_map_render(g);
            rpg_window_skill_draw(g);
            break;
        case RPG_SCENE_EQUIP:
            rpg_spriteset_map_render(g);
            rpg_window_equip_draw(g);
            break;
        case RPG_SCENE_SAVE:
            if (g->map) rpg_spriteset_map_render(g);
            rpg_window_savefile_draw(g, true);
            break;
        case RPG_SCENE_LOAD:
            if (g->map) rpg_spriteset_map_render(g);
            else render_scene_title(g);
            rpg_window_savefile_draw(g, false);
            break;
        case RPG_SCENE_BATTLE:
            rpg_spriteset_battle_render(g);
            rpg_window_battle_draw(g);
            rpg_window_message_draw(g);
            break;
        case RPG_SCENE_GAMEOVER:
            rpg_window_gameover_draw(g);
            break;
        case RPG_SCENE_MAP:
        default:
            render_scene_map(g);
            break;
    }

    if (g->fade_opacity > 1.0f) {
        uint8_t a = g->fade_opacity >= 255.0f ? 255 : (uint8_t)g->fade_opacity;
        rpg_gfx_fill_rect(0, 0, RPG_SCREEN_W, RPG_SCREEN_H, 0, 0, 0, a);
    }

    rpg_window_hud_draw(g, current_fps);
}
