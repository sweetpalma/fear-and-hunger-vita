#include "rpg_objects.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Game_Switches, Game_Variables, Game_SelfSwitches, Game_Party
 * ============================================================================ */

bool rpg_game_get_switch(const RpgGame *g, int id) {
    return (id > 0 && id < RPG_MAX_SWITCHES) ? (g->switches[id] != 0) : false;
}

void rpg_game_set_switch(RpgGame *g, int id, bool val) {
    if (id <= 0 || id >= RPG_MAX_SWITCHES) return;
    uint8_t b = val ? 1 : 0;
    if (g->switches[id] == b) return;
    g->switches[id] = b;
    g->map_needs_refresh = true;
}

int rpg_game_get_var(const RpgGame *g, int id) {
    return (id > 0 && id < RPG_MAX_VARS) ? g->vars[id] : 0;
}

void rpg_game_set_var(RpgGame *g, int id, int val) {
    if (id <= 0 || id >= RPG_MAX_VARS) return;
    if (g->vars[id] == val) return;
    g->vars[id] = val;
    g->map_needs_refresh = true;
}

bool rpg_game_get_self_switch(const RpgGame *g, int map_id, int ev_id, char ch) {
    for (int i = 0; i < g->self_sw_count; ++i) {
        if (g->self_sw[i].map_id == map_id && g->self_sw[i].event_id == ev_id && g->self_sw[i].ch == ch) {
            return g->self_sw[i].val;
        }
    }
    return false;
}

void rpg_game_set_self_switch(RpgGame *g, int map_id, int ev_id, char ch, bool val) {
    for (int i = 0; i < g->self_sw_count; ++i) {
        if (g->self_sw[i].map_id == map_id && g->self_sw[i].event_id == ev_id && g->self_sw[i].ch == ch) {
            if (g->self_sw[i].val != val) {
                g->self_sw[i].val = val;
                g->map_needs_refresh = true;
            }
            return;
        }
    }
    if (g->self_sw_count < RPG_MAX_SELF_SW) {
        g->self_sw[g->self_sw_count++] = (RpgSelfSwitchEntry){ map_id, ev_id, ch, val };
        g->map_needs_refresh = true;
    }
}

bool rpg_game_party_has_actor(const RpgGame *g, int actor_id) {
    for (int i = 0; i < g->party_count; ++i) {
        if (g->party[i] == actor_id) return true;
    }
    return false;
}

/* ============================================================================
 * Game_Actor, Inventory & StorageManager (Save / Load)
 * ============================================================================ */

static int actor_exp_for_level(const RpgGame *g, int class_id, int level) {
    if (level <= 1) return 0;
    int basis = 30, extra = 20, acc_a = 30, acc_b = 30;
    if (class_id > 0 && class_id < g->db.class_count) {
        const int *ep = g->db.classes[class_id].exp_params;
        if (ep[0] > 0 || ep[1] > 0) {
            basis = ep[0]; extra = ep[1]; acc_a = ep[2]; acc_b = ep[3];
        }
    }
    double lv = (double)level;
    double a = (double)acc_a, b = (double)acc_b;
    double denom = 6.0 + pow(lv - 1.0, 2.0) / 50.0 / (b > 0.0 ? b : 1.0);
    double val = (double)basis * pow(lv - 1.0, 0.9 + a / 250.0) * lv * (lv + 1.0) / denom + (lv - 1.0) * (double)extra;
    return (int)llround(val);
}

int rpg_actor_param(const RpgGame *g, int actor_id, int param_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS || param_id < 0 || param_id >= 8) return 1;
    const RpgActorState *a = &g->actors[actor_id];
    int lv = a->level;
    if (lv < 1) lv = 1;
    if (lv > 99) lv = 99;
    int val = (param_id == 0) ? 100 : (param_id == 1 ? 100 : 10);
    if (a->class_id > 0 && a->class_id < g->db.class_count) {
        val = g->db.classes[a->class_id].params[param_id][lv];
    }
    /* Add weapon & armor parameter bonuses */
    if (a->equips[0] > 0 && a->equips[0] < g->db.weapon_count) {
        val += g->db.weapons[a->equips[0]].params[param_id];
    }
    for (int s = 1; s < 5; ++s) {
        int aid = a->equips[s];
        if (aid > 0 && aid < g->db.armor_count) {
            val += g->db.armors[aid].params[param_id];
        }
    }
    if (param_id == 0 && val < 1) val = 1;
    if (param_id > 0 && val < 0) val = 0;
    return val;
}

void rpg_actor_change_hp(RpgGame *g, int actor_id, int delta, bool allow_death) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS) return;
    RpgActorState *a = &g->actors[actor_id];
    int mhp = rpg_actor_param(g, actor_id, 0);
    a->hp += delta;
    if (a->hp > mhp) a->hp = mhp;
    if (a->hp <= 0) {
        if (allow_death) { a->hp = 0; a->states[1] = 1; }
        else a->hp = 1;
    } else if (a->states[1]) {
        a->states[1] = 0;
    }
}

void rpg_actor_change_mp(RpgGame *g, int actor_id, int delta) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS) return;
    RpgActorState *a = &g->actors[actor_id];
    int mmp = rpg_actor_param(g, actor_id, 1);
    a->mp += delta;
    if (a->mp > mmp) a->mp = mmp;
    if (a->mp < 0) a->mp = 0;
}

void rpg_actor_add_state(RpgGame *g, int actor_id, int state_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS || state_id <= 0 || state_id >= RPG_MAX_STATES) return;
    g->actors[actor_id].states[state_id] = 1;
    if (state_id == 1) g->actors[actor_id].hp = 0;
}

void rpg_actor_remove_state(RpgGame *g, int actor_id, int state_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS || state_id <= 0 || state_id >= RPG_MAX_STATES) return;
    g->actors[actor_id].states[state_id] = 0;
    if (state_id == 1 && g->actors[actor_id].hp <= 0) g->actors[actor_id].hp = 1;
}

bool rpg_actor_has_state(const RpgGame *g, int actor_id, int state_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS || state_id <= 0 || state_id >= RPG_MAX_STATES) return false;
    return g->actors[actor_id].states[state_id] != 0;
}

bool rpg_actor_has_skill(const RpgGame *g, int actor_id, int skill_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS) return false;
    const RpgActorState *a = &g->actors[actor_id];
    for (int i = 0; i < a->skill_count; ++i) {
        if (a->skills[i] == skill_id) return true;
    }
    return false;
}

void rpg_actor_learn_skill(RpgGame *g, int actor_id, int skill_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS || skill_id <= 0) return;
    if (rpg_actor_has_skill(g, actor_id, skill_id)) return;
    RpgActorState *a = &g->actors[actor_id];
    if (a->skill_count < RPG_MAX_ACTOR_SKILLS) {
        a->skills[a->skill_count++] = skill_id;
    }
}

void rpg_actor_forget_skill(RpgGame *g, int actor_id, int skill_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS) return;
    RpgActorState *a = &g->actors[actor_id];
    for (int i = 0; i < a->skill_count; ++i) {
        if (a->skills[i] == skill_id) {
            memmove(&a->skills[i], &a->skills[i + 1], (size_t)(a->skill_count - i - 1) * sizeof(int));
            a->skill_count--;
            return;
        }
    }
}

void rpg_actor_recover_all(RpgGame *g, int actor_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS) return;
    RpgActorState *a = &g->actors[actor_id];
    memset(a->states, 0, sizeof(a->states));
    a->hp = rpg_actor_param(g, actor_id, 0);
    a->mp = rpg_actor_param(g, actor_id, 1);
}

void rpg_actor_change_equip(RpgGame *g, int actor_id, int slot, int item_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS || slot < 0 || slot >= 5) return;
    RpgActorState *a = &g->actors[actor_id];
    int old_id = a->equips[slot];
    if (old_id == item_id) return;
    if (slot == 0) {
        if (old_id > 0 && old_id < RPG_MAX_WEAPONS) g->weapons[old_id]++;
        if (item_id > 0 && item_id < RPG_MAX_WEAPONS && g->weapons[item_id] > 0) g->weapons[item_id]--;
    } else {
        if (old_id > 0 && old_id < RPG_MAX_ARMORS) g->armors[old_id]++;
        if (item_id > 0 && item_id < RPG_MAX_ARMORS && g->armors[item_id] > 0) g->armors[item_id]--;
    }
    a->equips[slot] = item_id;
    int mhp = rpg_actor_param(g, actor_id, 0);
    int mmp = rpg_actor_param(g, actor_id, 1);
    if (a->hp > mhp) a->hp = mhp;
    if (a->mp > mmp) a->mp = mmp;
}

static void apply_effects_to_actor(RpgGame *g, const RpgEffect *effects, int count, int target_id, bool *triggered_ce) {
    for (int i = 0; i < count; ++i) {
        const RpgEffect *e = &effects[i];
        if (e->code == 11) { /* Recover HP */
            int mhp = rpg_actor_param(g, target_id, 0);
            int delta = (int)((float)mhp * e->value1 + e->value2);
            rpg_actor_change_hp(g, target_id, delta, false);
        } else if (e->code == 12) { /* Recover MP */
            int mmp = rpg_actor_param(g, target_id, 1);
            int delta = (int)((float)mmp * e->value1 + e->value2);
            rpg_actor_change_mp(g, target_id, delta);
        } else if (e->code == 21) { /* Add State */
            rpg_actor_add_state(g, target_id, e->data_id);
        } else if (e->code == 22) { /* Remove State */
            rpg_actor_remove_state(g, target_id, e->data_id);
        } else if (e->code == 44 && !*triggered_ce) { /* Common Event */
            const RpgCommonEventData *ce = rpg_data_get_common_event(&g->db, e->data_id);
            if (ce && ce->cmds && ce->cmd_count > 0) {
                rpg_interp_setup(&g->main_interp, ce->cmds, ce->cmd_count, 0);
                *triggered_ce = true;
            }
        }
    }
}

bool rpg_game_use_item(RpgGame *g, int item_id, int target_actor_id) {
    if (item_id <= 0 || item_id >= g->db.item_count || item_id >= RPG_MAX_ITEMS) return false;
    if (g->items[item_id] <= 0) return false;
    const RpgItemData *it = &g->db.items[item_id];
    if (it->occasion == 1 || it->occasion == 3) return false; /* battle only or never */

    bool triggered_ce = false;
    if (it->scope == 8 || it->scope == 10) { /* All allies */
        for (int i = 0; i < g->party_count; ++i) {
            apply_effects_to_actor(g, it->effects, it->effect_count, g->party[i], &triggered_ce);
        }
    } else if (target_actor_id > 0) {
        apply_effects_to_actor(g, it->effects, it->effect_count, target_actor_id, &triggered_ce);
    } else if (g->party_count > 0) {
        apply_effects_to_actor(g, it->effects, it->effect_count, g->party[0], &triggered_ce);
    }

    if (it->consumable) {
        g->items[item_id]--;
        g->map_needs_refresh = true;
    }
    if (triggered_ce) {
        g->scene = RPG_SCENE_MAP;
    }
    return true;
}

bool rpg_game_use_skill(RpgGame *g, int actor_id, int skill_id, int target_actor_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS || skill_id <= 0 || skill_id >= g->db.skill_count) return false;
    const RpgSkillData *sk = &g->db.skills[skill_id];
    if (sk->occasion == 1 || sk->occasion == 3) return false;
    if (g->actors[actor_id].mp < sk->mp_cost) return false;

    g->actors[actor_id].mp -= sk->mp_cost;
    bool triggered_ce = false;
    if (sk->scope == 8 || sk->scope == 10) {
        for (int i = 0; i < g->party_count; ++i) {
            apply_effects_to_actor(g, sk->effects, sk->effect_count, g->party[i], &triggered_ce);
        }
    } else {
        int tid = (sk->scope == 11 || target_actor_id <= 0) ? actor_id : target_actor_id;
        apply_effects_to_actor(g, sk->effects, sk->effect_count, tid, &triggered_ce);
    }
    if (triggered_ce) {
        g->scene = RPG_SCENE_MAP;
    }
    return true;
}

/* Compact binary save format (magic "FHSAV001") */
typedef struct {
    char magic[8];
    uint32_t version;
    int map_id;
    int player_x, player_y, player_dir;
    bool player_transparent;
    char leader_name[64];
    int gold;
    int party_count;
    int party[8];
    bool menu_enabled;
    uint8_t switches[RPG_MAX_SWITCHES];
    int32_t vars[RPG_MAX_VARS];
    int16_t items[RPG_MAX_ITEMS];
    int16_t weapons[RPG_MAX_WEAPONS];
    int16_t armors[RPG_MAX_ARMORS];
    RpgActorState actors[RPG_MAX_ACTORS];
    int self_sw_count;
    RpgSelfSwitchEntry self_sw[RPG_MAX_SELF_SW];
} RpgSaveBlob;

bool rpg_game_save_slot(const RpgGame *g, int slot) {
    RpgSaveBlob *b = (RpgSaveBlob *)calloc(1, sizeof(RpgSaveBlob));
    if (!b) return false;
    memcpy(b->magic, "FHSAV001", 8);
    b->version = 1;
    b->map_id = g->map ? g->map->id : g->db.sys.start_map_id;
    b->player_x = g->player.x;
    b->player_y = g->player.y;
    b->player_dir = g->player.direction;
    b->player_transparent = g->player.transparent;
    if (g->party_count > 0 && g->party[0] > 0 && g->party[0] < RPG_MAX_ACTORS) {
        snprintf(b->leader_name, sizeof(b->leader_name), "%s", g->actors[g->party[0]].name);
    } else {
        snprintf(b->leader_name, sizeof(b->leader_name), "Survivor");
    }
    b->gold = g->gold;
    b->party_count = g->party_count;
    memcpy(b->party, g->party, sizeof(b->party));
    b->menu_enabled = g->menu_enabled;
    memcpy(b->switches, g->switches, sizeof(b->switches));
    memcpy(b->vars, g->vars, sizeof(b->vars));
    memcpy(b->items, g->items, sizeof(b->items));
    memcpy(b->weapons, g->weapons, sizeof(b->weapons));
    memcpy(b->armors, g->armors, sizeof(b->armors));
    memcpy(b->actors, g->actors, sizeof(b->actors));
    b->self_sw_count = g->self_sw_count;
    memcpy(b->self_sw, g->self_sw, sizeof(b->self_sw));

    bool ok = rpg_save_write(slot, b, sizeof(*b));
    free(b);
    if (ok) rpg_log_info("Saved slot %d (Map%03d, %d,%d)", slot, g->map ? g->map->id : 0, g->player.x, g->player.y);
    return ok;
}

bool rpg_game_load_slot(RpgGame *g, int slot) {
    size_t sz = 0;
    uint8_t *raw = rpg_save_read(slot, &sz);
    if (!raw || sz != sizeof(RpgSaveBlob)) {
        free(raw);
        return false;
    }
    const RpgSaveBlob *b = (const RpgSaveBlob *)raw;
    if (memcmp(b->magic, "FHSAV001", 8) != 0) {
        free(raw);
        return false;
    }

    rpg_game_new_game(g);
    g->gold = b->gold;
    g->party_count = b->party_count;
    memcpy(g->party, b->party, sizeof(g->party));
    g->menu_enabled = b->menu_enabled;
    memcpy(g->switches, b->switches, sizeof(g->switches));
    memcpy(g->vars, b->vars, sizeof(g->vars));
    memcpy(g->items, b->items, sizeof(g->items));
    memcpy(g->weapons, b->weapons, sizeof(g->weapons));
    memcpy(g->armors, b->armors, sizeof(g->armors));
    memcpy(g->actors, b->actors, sizeof(g->actors));
    g->self_sw_count = b->self_sw_count;
    memcpy(g->self_sw, b->self_sw, sizeof(g->self_sw));

    if (g->party_count > 0 && g->party[0] > 0 && g->party[0] < RPG_MAX_ACTORS) {
        snprintf(g->player.char_name, sizeof(g->player.char_name), "%s", g->actors[g->party[0]].char_name);
        g->player.char_index = g->actors[g->party[0]].char_index;
    }
    g->player.transparent = b->player_transparent;
    int map_id = b->map_id, px = b->player_x, py = b->player_y, dir = b->player_dir;
    free(raw);

    g->scene = RPG_SCENE_MAP;
    rpg_game_load_map(g, map_id, px, py, dir);
    rpg_log_info("Loaded slot %d (Map%03d, %d,%d)", slot, map_id, px, py);
    return true;
}

bool rpg_game_save_slot_info(int slot, char *out_summary, size_t out_sz) {
    size_t sz = 0;
    uint8_t *raw = rpg_save_read(slot, &sz);
    if (!raw || sz != sizeof(RpgSaveBlob)) {
        free(raw);
        snprintf(out_summary, out_sz, "Empty");
        return false;
    }
    const RpgSaveBlob *b = (const RpgSaveBlob *)raw;
    if (memcmp(b->magic, "FHSAV001", 8) != 0) {
        free(raw);
        snprintf(out_summary, out_sz, "Corrupt");
        return false;
    }
    snprintf(out_summary, out_sz, "%s  |  Map%03d  |  Party: %d", b->leader_name, b->map_id, b->party_count);
    free(raw);
    return true;
}

/* ============================================================================
 * Game_Map & Game_Event
 * ============================================================================ */

static bool page_conditions_met(const RpgGame *g, int ev_id, const RpgEventPage *p) {
    if (p->sw1_valid && !rpg_game_get_switch(g, p->sw1_id)) return false;
    if (p->sw2_valid && !rpg_game_get_switch(g, p->sw2_id)) return false;
    if (p->var_valid && rpg_game_get_var(g, p->var_id) < p->var_val) return false;
    if (p->self_sw_valid && !rpg_game_get_self_switch(g, g->map ? g->map->id : 0, ev_id, p->self_sw_ch)) return false;
    if (p->item_valid && (p->item_id <= 0 || p->item_id >= RPG_MAX_ITEMS || g->items[p->item_id] <= 0)) return false;
    if (p->actor_valid && !rpg_game_party_has_actor(g, p->actor_id)) return false;
    return true;
}

static void refresh_event(RpgGame *g, RpgEventState *es, const RpgMapEventData *ed) {
    if (es->erased) {
        es->active_page = -1;
        es->char_name[0] = '\0';
        es->tile_id = 0;
        es->parallel.active = false;
        return;
    }
    int found = -1;
    for (int p = ed->page_count - 1; p >= 0; --p) {
        if (page_conditions_met(g, ed->id, &ed->pages[p])) {
            found = p;
            break;
        }
    }
    if (found != es->active_page) {
        es->active_page = found;
        es->parallel.active = false;
        if (found >= 0) {
            const RpgEventPage *pg = &ed->pages[found];
            snprintf(es->char_name, sizeof(es->char_name), "%s", pg->char_name);
            es->char_index = pg->char_index;
            es->tile_id = pg->tile_id;
            es->direction = pg->direction ? pg->direction : 2;
            es->pattern = pg->pattern;
            es->priority_type = pg->priority_type;
            es->through = pg->through;
            es->walk_anime = pg->walk_anime;
            es->step_anime = pg->step_anime;
            es->direction_fix = pg->direction_fix;
            es->opacity = 255;
            es->blend_mode = 0;
            es->move_type = pg->move_type;
            es->move_speed = pg->move_speed > 0 ? pg->move_speed : 3;
            es->move_freq = pg->move_freq > 0 ? pg->move_freq : 3;
            es->stop_count = 0;
            if (!es->route.forcing) {
                memset(&es->route, 0, sizeof(es->route));
                if (pg->move_type == 3 && pg->move_route) {
                    es->route.list = yyjson_obj_get(pg->move_route, "list");
                    yyjson_val *rep = yyjson_obj_get(pg->move_route, "repeat");
                    yyjson_val *skp = yyjson_obj_get(pg->move_route, "skippable");
                    es->route.repeat = rep ? yyjson_get_bool(rep) : true;
                    es->route.skippable = skp ? yyjson_get_bool(skp) : false;
                    es->route.active = (es->route.list != NULL && yyjson_is_arr(es->route.list));
                }
            }
            if (pg->trigger == 4 && pg->cmds && pg->cmd_count > 0) {
                rpg_interp_setup(&es->parallel, pg->cmds, pg->cmd_count, ed->id);
            }
        } else {
            es->char_name[0] = '\0';
            es->tile_id = 0;
            es->through = true;
            es->move_type = 0;
            if (!es->route.forcing) memset(&es->route, 0, sizeof(es->route));
        }
    }
}

void rpg_game_refresh_map(RpgGame *g) {
    if (!g->map) return;
    for (int i = 1; i <= g->map->max_event_id; ++i) {
        if (g->map->events[i]) {
            refresh_event(g, &g->ev_states[i], g->map->events[i]);
        }
    }
    /* Refresh parallel common events */
    for (int i = 0; i < g->ce_interp_count; ++i) {
        const RpgCommonEventData *ce = &g->db.common_events[i];
        if (ce->id > 0 && ce->trigger == 2) {
            bool on = rpg_game_get_switch(g, ce->switch_id);
            if (on && !g->ce_interps[i].active) {
                const RpgCommonEventData *loaded = rpg_data_get_common_event(&g->db, ce->id);
                if (loaded && loaded->cmds && loaded->cmd_count > 0) {
                    rpg_interp_setup(&g->ce_interps[i], loaded->cmds, loaded->cmd_count, 0);
                }
            } else if (!on) {
                g->ce_interps[i].active = false;
            }
        }
    }
    g->map_needs_refresh = false;
}

void rpg_game_center_camera(RpgGame *g) {
    if (!g->map) return;
    float screen_tiles_x = (float)RPG_SCREEN_W / 48.0f;
    float screen_tiles_y = (float)RPG_SCREEN_H / 48.0f;
    float dx = g->player.real_x - (screen_tiles_x - 1.0f) * 0.5f;
    float dy = g->player.real_y - (screen_tiles_y - 1.0f) * 0.5f;
    float max_x = (float)g->map->width - screen_tiles_x;
    float max_y = (float)g->map->height - screen_tiles_y;
    if (max_x < 0.0f) dx = max_x * 0.5f;
    else { if (dx < 0.0f) dx = 0.0f; if (dx > max_x) dx = max_x; }
    if (max_y < 0.0f) dy = max_y * 0.5f;
    else { if (dy < 0.0f) dy = 0.0f; if (dy > max_y) dy = max_y; }
    g->display_x = dx;
    g->display_y = dy;
}

bool rpg_game_init(RpgGame *g) {
    memset(g, 0, sizeof(*g));
    if (!rpg_data_load_database(&g->db)) return false;

    g->ce_interp_count = g->db.common_event_count;
    if (g->ce_interp_count > 0) {
        g->ce_interps = (RpgInterpreter *)calloc((size_t)g->ce_interp_count, sizeof(RpgInterpreter));
    }

    rpg_gfx_load_font("fonts/Eczar-Regular.ttf", 24.0f);
    rpg_gfx_get_texture("img/system/Window.png", true);
    rpg_gfx_get_texture("img/system/IconSet.png", true);

    /* Start directly at Title Screen (fast boot!) */
    rpg_game_goto_title(g);
    return true;
}

void rpg_game_shutdown(RpgGame *g) {
    rpg_data_free_troop(g->battle.troop);
    rpg_data_free_map(g->map);
    free(g->ev_states);
    free(g->ce_interps);
    rpg_data_free_database(&g->db);
    memset(g, 0, sizeof(*g));
}

void rpg_game_goto_title(RpgGame *g) {
    rpg_data_free_troop(g->battle.troop);
    memset(&g->battle, 0, sizeof(g->battle));
    rpg_data_free_map(g->map);
    g->map = NULL;
    free(g->ev_states);
    g->ev_states = NULL;
    g->ev_state_count = 0;
    rpg_gfx_evict_non_resident();
    g->scene = RPG_SCENE_TITLE;
    g->title_cursor = 0;
    g->fade_opacity = 0.0f;
    g->fade_target = 0.0f;
    rpg_log_info("Scene -> TITLE");
}

void rpg_game_new_game(RpgGame *g) {
    memset(g->switches, 0, sizeof(g->switches));
    memset(g->vars, 0, sizeof(g->vars));
    memset(g->items, 0, sizeof(g->items));
    memset(g->weapons, 0, sizeof(g->weapons));
    memset(g->armors, 0, sizeof(g->armors));
    memset(g->actors, 0, sizeof(g->actors));
    memset(g->pictures, 0, sizeof(g->pictures));
    g->self_sw_count = 0;
    g->gold = 0;
    g->menu_enabled = true;
    g->party_count = g->db.sys.party_count;
    for (int i = 0; i < g->party_count; ++i) g->party[i] = g->db.sys.party_members[i];
    for (int i = 1; i < g->db.actor_count && i < RPG_MAX_ACTORS; ++i) {
        const RpgActorData *src = &g->db.actors[i];
        RpgActorState *dst = &g->actors[i];
        dst->id = src->id;
        snprintf(dst->name, sizeof(dst->name), "%s", src->name);
        snprintf(dst->char_name, sizeof(dst->char_name), "%s", src->char_name);
        dst->char_index = src->char_index;
        snprintf(dst->face_name, sizeof(dst->face_name), "%s", src->face_name);
        dst->face_index = src->face_index;
        dst->class_id = src->class_id > 0 ? src->class_id : 1;
        dst->level = src->initial_level > 0 ? src->initial_level : 1;
        dst->exp = actor_exp_for_level(g, dst->class_id, dst->level);
        memcpy(dst->equips, src->equips, sizeof(dst->equips));
        dst->hp = rpg_actor_param(g, i, 0);
        dst->mp = rpg_actor_param(g, i, 1);
        dst->tp = 0;
    }

    memset(&g->player, 0, sizeof(g->player));
    g->player.direction = 2;
    g->player.pattern = 1;
    g->player.move_speed = 4;
    g->player.move_freq = 6;
    g->player.walk_anime = true;
    g->player.opacity = 255;
    g->player.transparent = g->db.sys.opt_transparent;
    if (g->party_count > 0 && g->party[0] > 0 && g->party[0] < RPG_MAX_ACTORS) {
        snprintf(g->player.char_name, sizeof(g->player.char_name), "%s", g->actors[g->party[0]].char_name);
        g->player.char_index = g->actors[g->party[0]].char_index;
    }

    g->main_interp.active = false;
    memset(&g->msg, 0, sizeof(g->msg));
    g->fade_opacity = 0.0f;
    g->fade_target = 0.0f;
    memset(g->tone, 0, sizeof(g->tone));
    memset(g->tone_target, 0, sizeof(g->tone_target));
    g->tone_duration = 0;
    g->flash_alpha = 0.0f;
    g->flash_duration = 0;
    g->shake_duration = 0;
    g->shake_x = 0.0f;
    g->gab_timer = 0;
    g->gab_text[0] = '\0';
    g->gab_pending[0] = '\0';

    g->scene = RPG_SCENE_MAP;
    rpg_game_load_map(g, g->db.sys.start_map_id, g->db.sys.start_x, g->db.sys.start_y, 2);
}

void rpg_game_load_map(RpgGame *g, int map_id, int px, int py, int dir) {
    rpg_data_free_map(g->map);
    free(g->ev_states);
    g->map = NULL;
    g->ev_states = NULL;
    g->ev_state_count = 0;
    rpg_gfx_evict_non_resident();

    g->map = rpg_data_load_map(map_id);
    if (!g->map) return;

    g->ev_state_count = g->map->max_event_id + 1;
    g->ev_states = (RpgEventState *)calloc((size_t)g->ev_state_count, sizeof(RpgEventState));
    for (int i = 1; i <= g->map->max_event_id; ++i) {
        RpgMapEventData *ed = g->map->events[i];
        if (!ed) continue;
        RpgEventState *es = &g->ev_states[i];
        es->id = ed->id;
        es->x = ed->x;
        es->y = ed->y;
        es->real_x = (float)ed->x;
        es->real_y = (float)ed->y;
        es->direction = 2;
        es->pattern = 1;
        es->opacity = 255;
        es->move_speed = 3;
        es->move_freq = 3;
        es->active_page = -1;
    }

    g->player.x = px;
    g->player.y = py;
    g->player.real_x = (float)px;
    g->player.real_y = (float)py;
    g->player.jump_count = 0;
    g->player.jump_peak = 0;
    memset(&g->player.route, 0, sizeof(g->player.route));
    if (dir > 0) g->player.direction = dir;

    g->parallax_x = 0.0f;
    g->parallax_y = 0.0f;
    g->main_interp.active = false;
    g->transfer_pending = false;
    rpg_game_refresh_map(g);
    rpg_game_center_camera(g);
    rpg_log_info("Entered Map%03d at (%d, %d)", map_id, px, py);
}

/* ============================================================================
 * Passability & Game_Player
 * ============================================================================ */

static int dir_dx(int d) { return d == 4 ? -1 : (d == 6 ? 1 : 0); }
static int dir_dy(int d) { return d == 8 ? -1 : (d == 2 ? 1 : 0); }
static int dir_bit(int d) {
    switch (d) {
        case 2: return 0x01;
        case 4: return 0x02;
        case 6: return 0x04;
        case 8: return 0x08;
        default: return 0x0F;
    }
}
static int rev_dir(int d) { return 10 - d; }

static bool tile_passable(const RpgGame *g, int x, int y, int bit) {
    if (!g->map || x < 0 || y < 0 || x >= g->map->width || y >= g->map->height) return false;
    int tid = g->map->tileset_id;
    if (tid <= 0 || tid >= g->db.tileset_count) return true;
    const RpgTilesetData *ts = &g->db.tilesets[tid];
    if (!ts->flags) return true;

    int w = g->map->width, h = g->map->height;
    /* Check layers 3 down to 0 (MV passability rule: out-of-range tileId has flag 0 -> passable) */
    for (int z = 3; z >= 0; --z) {
        uint16_t tile_id = g->map->tiles[(z * h + y) * w + x];
        if (tile_id == 0) continue;
        uint16_t fl = (tile_id < ts->flags_count) ? ts->flags[tile_id] : 0;
        if (fl & 0x10) continue; /* star/overhead tile doesn't affect passage */
        if ((fl & bit) == 0) return true;
        if ((fl & bit) == bit) return false;
    }
    return false;
}

bool rpg_game_can_pass(const RpgGame *g, int x, int y, int dir, bool is_player, int ignore_ev_id) {
    int nx = x + dir_dx(dir);
    int ny = y + dir_dy(dir);
    if (!g->map || nx < 0 || ny < 0 || nx >= g->map->width || ny >= g->map->height) return false;
    if (is_player && g->player.through) return true;

    if (!tile_passable(g, x, y, dir_bit(dir))) return false;
    if (!tile_passable(g, nx, ny, dir_bit(rev_dir(dir)))) return false;

    /* Collide with same-priority non-through events */
    for (int i = 1; i <= g->map->max_event_id; ++i) {
        if (i == ignore_ev_id || !g->map->events[i]) continue;
        const RpgEventState *es = &g->ev_states[i];
        if (es->active_page >= 0 && !es->erased && !es->through && es->priority_type == 1) {
            if (es->x == nx && es->y == ny) return false;
        }
    }
    return true;
}

static bool try_start_event_at(RpgGame *g, int x, int y, int trigger_mask) {
    if (!g->map || g->main_interp.active) return false;
    for (int i = 1; i <= g->map->max_event_id; ++i) {
        RpgMapEventData *ed = g->map->events[i];
        if (!ed) continue;
        RpgEventState *es = &g->ev_states[i];
        if (es->active_page < 0 || es->erased) continue;
        if (es->x != x || es->y != y) continue;
        const RpgEventPage *pg = &ed->pages[es->active_page];
        if ((trigger_mask & (1 << pg->trigger)) && pg->cmds && pg->cmd_count > 0) {
            if (!pg->direction_fix) es->direction = rev_dir(g->player.direction);
            rpg_interp_setup(&g->main_interp, pg->cmds, pg->cmd_count, ed->id);
            return true;
        }
    }
    return false;
}

void rpg_game_update_screen(RpgGame *g) {
    if (g->tone_duration > 0) {
        float d = (float)g->tone_duration;
        for (int i = 0; i < 4; ++i) {
            g->tone[i] = (g->tone[i] * (d - 1.0f) + g->tone_target[i]) / d;
        }
        g->tone_duration--;
    }
    if (g->flash_duration > 0) {
        float d = (float)g->flash_duration;
        g->flash_alpha = g->flash_alpha * (d - 1.0f) / d;
        g->flash_duration--;
        if (g->flash_duration == 0) g->flash_alpha = 0.0f;
    }
    if (g->shake_duration > 0 || fabsf(g->shake_x) > 0.01f) {
        float delta = (g->shake_power * g->shake_speed * (float)g->shake_dir) / 10.0f;
        if (g->shake_duration <= 1 && g->shake_x * (g->shake_x + delta) < 0.0f) {
            g->shake_x = 0.0f;
        } else {
            g->shake_x += delta;
        }
        if (g->shake_x > g->shake_power * 2.0f) g->shake_dir = -1;
        if (g->shake_x < -g->shake_power * 2.0f) g->shake_dir = 1;
        if (g->shake_duration > 0) g->shake_duration--;
    }
    if (g->map && g->map->parallax_name[0]) {
        if (g->map->parallax_loop_x) g->parallax_x += (float)g->map->parallax_sx / 64.0f;
        if (g->map->parallax_loop_y) g->parallax_y += (float)g->map->parallax_sy / 64.0f;
    }
    if (g->gab_timer > 0) {
        g->gab_timer--;
        if (g->gab_timer == 0) g->gab_text[0] = '\0';
    }
}

void rpg_game_update_pictures(RpgGame *g) {
    for (int i = 1; i <= RPG_MAX_PICTURES; ++i) {
        RpgPicture *p = &g->pictures[i];
        if (!p->active || p->move_duration <= 0) continue;
        float d = (float)p->move_duration;
        p->x = (p->x * (d - 1.0f) + p->target_x) / d;
        p->y = (p->y * (d - 1.0f) + p->target_y) / d;
        p->scale_x = (p->scale_x * (d - 1.0f) + p->target_sx) / d;
        p->scale_y = (p->scale_y * (d - 1.0f) + p->target_sy) / d;
        p->opacity = (p->opacity * (d - 1.0f) + p->target_op) / d;
        p->move_duration--;
    }
}

/* ============================================================================
 * Unified Character Movement, Autonomous AI & Move Route Execution
 * ============================================================================ */

static int turn_right_90(int d) {
    switch (d) { case 2: return 4; case 4: return 8; case 6: return 2; case 8: return 6; default: return d; }
}
static int turn_left_90(int d) {
    switch (d) { case 2: return 6; case 4: return 2; case 6: return 8; case 8: return 4; default: return d; }
}
static int rand_dir(void) {
    static const int dirs[4] = { 2, 4, 6, 8 };
    return dirs[rand() & 3];
}

typedef struct {
    int *x, *y;
    float *real_x, *real_y;
    int *direction, *pattern;
    float *anime_count;
    int *move_speed, *move_freq;
    bool *through, *transparent, *walk_anime, *step_anime, *direction_fix;
    uint8_t *opacity;
    int *blend_mode;
    int *jump_peak, *jump_count;
    RpgMoveRouteState *route;
    char *char_name;
    size_t char_name_sz;
    int *char_index;
    bool is_player;
    int event_id;
} CharView;

static CharView view_player(RpgGame *g) {
    RpgPlayerState *p = &g->player;
    return (CharView){
        &p->x, &p->y, &p->real_x, &p->real_y, &p->direction, &p->pattern, &p->anime_count,
        &p->move_speed, &p->move_freq, &p->through, &p->transparent, &p->walk_anime, &p->step_anime,
        &p->direction_fix, &p->opacity, &p->blend_mode, &p->jump_peak, &p->jump_count, &p->route,
        p->char_name, sizeof(p->char_name), &p->char_index, true, 0
    };
}

static CharView view_event(RpgEventState *es) {
    return (CharView){
        &es->x, &es->y, &es->real_x, &es->real_y, &es->direction, &es->pattern, &es->anime_count,
        &es->move_speed, &es->move_freq, &es->through, &es->transparent, &es->walk_anime, &es->step_anime,
        &es->direction_fix, &es->opacity, &es->blend_mode, &es->jump_peak, &es->jump_count, &es->route,
        es->char_name, sizeof(es->char_name), &es->char_index, false, es->id
    };
}

static bool char_can_pass(const RpgGame *g, const CharView *c, int dir) {
    if (*c->through) {
        int nx = *c->x + dir_dx(dir), ny = *c->y + dir_dy(dir);
        return g->map && nx >= 0 && ny >= 0 && nx < g->map->width && ny < g->map->height;
    }
    if (!rpg_game_can_pass(g, *c->x, *c->y, dir, c->is_player, c->event_id)) return false;
    /* Events also collide with the player when same priority */
    if (!c->is_player && g->map && c->event_id > 0 && c->event_id <= g->map->max_event_id) {
        if (g->ev_states[c->event_id].priority_type == 1 && !g->player.through) {
            int nx = *c->x + dir_dx(dir), ny = *c->y + dir_dy(dir);
            if (nx == g->player.x && ny == g->player.y) return false;
        }
    }
    return true;
}

static bool char_move_straight(RpgGame *g, CharView *c, int dir) {
    if (!*c->direction_fix) *c->direction = dir;
    if (char_can_pass(g, c, dir)) {
        *c->x += dir_dx(dir);
        *c->y += dir_dy(dir);
        return true;
    }
    /* Event Touch (trigger == 2): if an event bumps into the player, start it! */
    if (!c->is_player && !g->main_interp.active && !g->msg.active) {
        int nx = *c->x + dir_dx(dir), ny = *c->y + dir_dy(dir);
        if (nx == g->player.x && ny == g->player.y) {
            try_start_event_at(g, *c->x, *c->y, (1 << 2));
        }
    }
    return false;
}

static bool char_move_diag(RpgGame *g, CharView *c, int horz, int vert) {
    if (!*c->direction_fix) {
        if (*c->direction == rev_dir(horz)) *c->direction = horz;
        if (*c->direction == rev_dir(vert)) *c->direction = vert;
    }
    if (char_can_pass(g, c, horz) && char_can_pass(g, c, vert)) {
        *c->x += dir_dx(horz);
        *c->y += dir_dy(vert);
        return true;
    }
    return false;
}

static void char_turn_toward_player(const RpgGame *g, CharView *c) {
    if (*c->direction_fix) return;
    int sx = *c->x - g->player.x;
    int sy = *c->y - g->player.y;
    if (abs(sx) > abs(sy)) *c->direction = (sx > 0) ? 4 : 6;
    else if (sy != 0)      *c->direction = (sy > 0) ? 8 : 2;
}

static void char_turn_away_from_player(const RpgGame *g, CharView *c) {
    if (*c->direction_fix) return;
    int sx = *c->x - g->player.x;
    int sy = *c->y - g->player.y;
    if (abs(sx) > abs(sy)) *c->direction = (sx > 0) ? 6 : 4;
    else if (sy != 0)      *c->direction = (sy > 0) ? 2 : 8;
}

static bool char_move_toward_player(RpgGame *g, CharView *c) {
    int sx = *c->x - g->player.x;
    int sy = *c->y - g->player.y;
    if (abs(sx) > abs(sy)) {
        if (char_move_straight(g, c, sx > 0 ? 4 : 6)) return true;
        if (sy != 0) return char_move_straight(g, c, sy > 0 ? 8 : 2);
    } else if (sy != 0) {
        if (char_move_straight(g, c, sy > 0 ? 8 : 2)) return true;
        if (sx != 0) return char_move_straight(g, c, sx > 0 ? 4 : 6);
    }
    return false;
}

static bool char_move_away_from_player(RpgGame *g, CharView *c) {
    int sx = *c->x - g->player.x;
    int sy = *c->y - g->player.y;
    if (abs(sx) > abs(sy)) {
        if (char_move_straight(g, c, sx > 0 ? 6 : 4)) return true;
        if (sy != 0) return char_move_straight(g, c, sy > 0 ? 2 : 8);
    } else if (sy != 0) {
        if (char_move_straight(g, c, sy > 0 ? 2 : 8)) return true;
        if (sx != 0) return char_move_straight(g, c, sx > 0 ? 6 : 4);
    }
    return false;
}

static bool char_is_moving(const CharView *c) {
    return *c->jump_count > 0 || fabsf(*c->real_x - (float)*c->x) > 0.001f || fabsf(*c->real_y - (float)*c->y) > 0.001f;
}

static void char_update_motion(RpgGame *g, CharView *c, bool dash) {
    if (*c->jump_count > 0) {
        int jc = *c->jump_count;
        *c->real_x = (*c->real_x * (float)(jc - 1) + (float)*c->x) / (float)jc;
        *c->real_y = (*c->real_y * (float)(jc - 1) + (float)*c->y) / (float)jc;
        (*c->jump_count)--;
        if (*c->jump_count == 0) {
            *c->real_x = (float)*c->x;
            *c->real_y = (float)*c->y;
            *c->jump_peak = 0;
        }
        if (c->is_player) rpg_game_center_camera(g);
        return;
    }

    bool moving = (fabsf(*c->real_x - (float)*c->x) > 0.001f || fabsf(*c->real_y - (float)*c->y) > 0.001f);
    if (moving) {
        float speed = powf(2.0f, (float)(*c->move_speed + (dash ? 1 : 0))) / 256.0f;
        if (*c->real_x < (float)*c->x) { *c->real_x += speed; if (*c->real_x > (float)*c->x) *c->real_x = (float)*c->x; }
        if (*c->real_x > (float)*c->x) { *c->real_x -= speed; if (*c->real_x < (float)*c->x) *c->real_x = (float)*c->x; }
        if (*c->real_y < (float)*c->y) { *c->real_y += speed; if (*c->real_y > (float)*c->y) *c->real_y = (float)*c->y; }
        if (*c->real_y > (float)*c->y) { *c->real_y -= speed; if (*c->real_y < (float)*c->y) *c->real_y = (float)*c->y; }
        if (*c->walk_anime) {
            *c->anime_count += 0.15f;
            if (*c->anime_count >= 1.0f) {
                *c->anime_count = 0.0f;
                *c->pattern = (*c->pattern + 1) % 4;
            }
        }
        if (c->is_player) rpg_game_center_camera(g);
    } else if (*c->step_anime) {
        *c->anime_count += 0.12f;
        if (*c->anime_count >= 1.0f) {
            *c->anime_count = 0.0f;
            *c->pattern = (*c->pattern + 1) % 4;
        }
    } else if (*c->walk_anime) {
        *c->pattern = 1;
    }
}

static void char_process_move_route(RpgGame *g, CharView *c) {
    RpgMoveRouteState *r = c->route;
    if (!r->active || !r->list) return;
    if (r->wait_count > 0) {
        r->wait_count--;
        return;
    }

    size_t len = yyjson_arr_size(r->list);
    if (r->index >= (int)len) {
        if (r->repeat && len > 0) { r->index = 0; }
        else { r->active = false; r->forcing = false; return; }
    }

    yyjson_val *mc = yyjson_arr_get(r->list, (size_t)r->index);
    if (!mc) { r->active = false; r->forcing = false; return; }

    yyjson_val *cv = yyjson_obj_get(mc, "code");
    int code = cv ? (int)yyjson_get_sint(cv) : 0;
    yyjson_val *ps = yyjson_obj_get(mc, "parameters");

    if (code == 0) {
        if (r->repeat && r->index > 0) { r->index = 0; }
        else { r->active = false; r->forcing = false; }
        return;
    }

    bool moved = true;
    switch (code) {
        case 1: moved = char_move_straight(g, c, 2); break;
        case 2: moved = char_move_straight(g, c, 4); break;
        case 3: moved = char_move_straight(g, c, 6); break;
        case 4: moved = char_move_straight(g, c, 8); break;
        case 5: moved = char_move_diag(g, c, 4, 2); break;
        case 6: moved = char_move_diag(g, c, 6, 2); break;
        case 7: moved = char_move_diag(g, c, 4, 8); break;
        case 8: moved = char_move_diag(g, c, 6, 8); break;
        case 9: moved = char_move_straight(g, c, rand_dir()); break;
        case 10: moved = char_move_toward_player(g, c); break;
        case 11: moved = char_move_away_from_player(g, c); break;
        case 12: moved = char_move_straight(g, c, *c->direction); break;
        case 13: {
            bool prev_fix = *c->direction_fix;
            *c->direction_fix = true;
            moved = char_move_straight(g, c, rev_dir(*c->direction));
            *c->direction_fix = prev_fix;
            break;
        }
        case 14: { /* Jump (dx, dy) */
            int jx = (ps && yyjson_arr_get(ps, 0)) ? (int)yyjson_get_sint(yyjson_arr_get(ps, 0)) : 0;
            int jy = (ps && yyjson_arr_get(ps, 1)) ? (int)yyjson_get_sint(yyjson_arr_get(ps, 1)) : 0;
            *c->x += jx;
            *c->y += jy;
            int dist = (int)roundf(sqrtf((float)(jx * jx + jy * jy)));
            *c->jump_peak = 10 + dist - *c->move_speed;
            if (*c->jump_peak < 4) *c->jump_peak = 4;
            *c->jump_count = (*c->jump_peak) * 2;
            break;
        }
        case 15: /* Wait */
            r->wait_count = (ps && yyjson_arr_get(ps, 0)) ? (int)yyjson_get_sint(yyjson_arr_get(ps, 0)) - 1 : 0;
            if (r->wait_count < 0) r->wait_count = 0;
            break;
        case 16: if (!*c->direction_fix) *c->direction = 2; break;
        case 17: if (!*c->direction_fix) *c->direction = 4; break;
        case 18: if (!*c->direction_fix) *c->direction = 6; break;
        case 19: if (!*c->direction_fix) *c->direction = 8; break;
        case 20: if (!*c->direction_fix) *c->direction = turn_right_90(*c->direction); break;
        case 21: if (!*c->direction_fix) *c->direction = turn_left_90(*c->direction); break;
        case 22: if (!*c->direction_fix) *c->direction = rev_dir(*c->direction); break;
        case 23: if (!*c->direction_fix) *c->direction = (rand() & 1) ? turn_right_90(*c->direction) : turn_left_90(*c->direction); break;
        case 24: if (!*c->direction_fix) *c->direction = rand_dir(); break;
        case 25: char_turn_toward_player(g, c); break;
        case 26: char_turn_away_from_player(g, c); break;
        case 27: if (ps && yyjson_arr_get(ps, 0)) rpg_game_set_switch(g, (int)yyjson_get_sint(yyjson_arr_get(ps, 0)), true); break;
        case 28: if (ps && yyjson_arr_get(ps, 0)) rpg_game_set_switch(g, (int)yyjson_get_sint(yyjson_arr_get(ps, 0)), false); break;
        case 29: if (ps && yyjson_arr_get(ps, 0)) *c->move_speed = (int)yyjson_get_sint(yyjson_arr_get(ps, 0)); break;
        case 30: if (ps && yyjson_arr_get(ps, 0)) *c->move_freq = (int)yyjson_get_sint(yyjson_arr_get(ps, 0)); break;
        case 31: *c->walk_anime = true; break;
        case 32: *c->walk_anime = false; break;
        case 33: *c->step_anime = true; break;
        case 34: *c->step_anime = false; break;
        case 35: *c->direction_fix = true; break;
        case 36: *c->direction_fix = false; break;
        case 37: *c->through = true; break;
        case 38: *c->through = false; break;
        case 39: *c->transparent = true; break;
        case 40: *c->transparent = false; break;
        case 41:
            if (ps) {
                yyjson_val *cn = yyjson_arr_get(ps, 0);
                yyjson_val *ci = yyjson_arr_get(ps, 1);
                if (cn && yyjson_is_str(cn)) {
                    snprintf(c->char_name, c->char_name_sz, "%s", yyjson_get_str(cn));
                    *c->char_index = ci ? (int)yyjson_get_sint(ci) : 0;
                }
            }
            break;
        case 42:
            if (ps && yyjson_arr_get(ps, 0)) {
                int op = (int)yyjson_get_sint(yyjson_arr_get(ps, 0));
                if (op < 0) op = 0;
                if (op > 255) op = 255;
                *c->opacity = (uint8_t)op;
            }
            break;
        case 43:
            if (ps && yyjson_arr_get(ps, 0)) *c->blend_mode = (int)yyjson_get_sint(yyjson_arr_get(ps, 0));
            break;
        default:
            break;
    }

    if (moved || r->skippable) {
        r->index++;
    }
}

void rpg_game_update_events(RpgGame *g) {
    if (!g->map) return;
    for (int i = 1; i <= g->map->max_event_id; ++i) {
        if (!g->map->events[i]) continue;
        RpgEventState *es = &g->ev_states[i];
        if (es->active_page < 0 || es->erased) continue;

        CharView cv = view_event(es);
        bool was_moving = char_is_moving(&cv);
        char_update_motion(g, &cv, false);
        if (was_moving || char_is_moving(&cv)) {
            es->stop_count = 0;
            continue;
        }

        if (es->route.forcing && es->route.active) {
            char_process_move_route(g, &cv);
            continue;
        }

        /* Autonomous movement only when no main cutscene/message is active */
        if (g->main_interp.active || g->msg.active || es->move_type == 0) continue;

        es->stop_count++;
        int threshold = (5 - es->move_freq) * 30;
        if (threshold < 0) threshold = 0;
        if (es->stop_count > threshold) {
            es->stop_count = 0;
            if (es->move_type == 1) {
                /* Random movement */
                int r = rand() % 6;
                if (r < 4) char_move_straight(g, &cv, rand_dir());
            } else if (es->move_type == 2) {
                /* Approach player (MV formula: 2/3 toward, 1/6 random, 1/6 forward) */
                int r = rand() % 6;
                if (r < 4) char_move_toward_player(g, &cv);
                else if (r == 4) char_move_straight(g, &cv, rand_dir());
                else char_move_straight(g, &cv, es->direction);
            } else if (es->move_type == 3 && es->route.active) {
                char_process_move_route(g, &cv);
            }
        }
    }
}

void rpg_game_update_player(RpgGame *g, const RpgInput *in) {
    RpgPlayerState *p = &g->player;
    CharView cv = view_player(g);
    bool was_moving = char_is_moving(&cv);

    if (was_moving) {
        bool dash = !p->route.forcing && rpg_input_down(in, RPG_BTN_DASH);
        char_update_motion(g, &cv, dash);
        if (!char_is_moving(&cv) && !p->route.forcing) {
            /* Arrived on tile: check Player Touch (1) / Event Touch (2) */
            try_start_event_at(g, p->x, p->y, (1 << 1) | (1 << 2));
        }
        return;
    }

    if (p->route.forcing && p->route.active) {
        char_process_move_route(g, &cv);
        return;
    }

    if (p->walk_anime && !p->step_anime) p->pattern = 1;
    else if (p->step_anime) char_update_motion(g, &cv, false);

    if (g->main_interp.active || g->msg.active) return;

    int dir = 0;
    if (rpg_input_down(in, RPG_BTN_DOWN)) dir = 2;
    else if (rpg_input_down(in, RPG_BTN_LEFT)) dir = 4;
    else if (rpg_input_down(in, RPG_BTN_RIGHT)) dir = 6;
    else if (rpg_input_down(in, RPG_BTN_UP)) dir = 8;

    if (dir != 0) {
        if (!p->direction_fix) p->direction = dir;
        if (rpg_game_can_pass(g, p->x, p->y, dir, true, 0)) {
            p->x += dir_dx(dir);
            p->y += dir_dy(dir);
        } else {
            /* Bump into event with Player Touch / Event Touch */
            try_start_event_at(g, p->x + dir_dx(dir), p->y + dir_dy(dir), (1 << 1) | (1 << 2));
        }
    } else if (rpg_input_triggered(in, RPG_BTN_OK)) {
        if (!try_start_event_at(g, p->x, p->y, (1 << 0))) {
            try_start_event_at(g, p->x + dir_dx(p->direction), p->y + dir_dy(p->direction), (1 << 0));
        }
    }
}

/* ============================================================================
 * Game_Interpreter
 * ============================================================================ */

void rpg_interp_setup(RpgInterpreter *it, const RpgCmd *cmds, int cmd_count, int event_id) {
    memset(it, 0, sizeof(*it));
    it->active = true;
    it->event_id = event_id;
    it->depth = 1;
    it->stack[0].cmds = cmds;
    it->stack[0].cmd_count = cmd_count;
    it->stack[0].index = 0;
}

/* Strip RPG Maker MV text escape codes (\C[n], \., \|, \!, \>, \<, \^, \N[n], \V[n]) */
static void format_mv_text(const RpgGame *g, const char *src, char *dst, size_t dst_sz) {
    size_t out = 0;
    for (size_t i = 0; src[i] && out + 1 < dst_sz; ) {
        if (src[i] == '\\' && src[i + 1]) {
            char c = src[i + 1];
            if (c == '\\') { dst[out++] = '\\'; i += 2; continue; }
            if (c == '.' || c == '|' || c == '!' || c == '>' || c == '<' || c == '^' || c == '{' || c == '}') {
                i += 2;
                continue;
            }
            if ((c == 'N' || c == 'n' || c == 'V' || c == 'v' || c == 'C' || c == 'c' || c == 'I' || c == 'i' || c == 'f' || c == 'F') && src[i + 2] == '[') {
                const char *rb = strchr(src + i + 3, ']');
                if (rb) {
                    int num = atoi(src + i + 3);
                    if ((c == 'N' || c == 'n') && num > 0 && num < RPG_MAX_ACTORS) {
                        const char *nm = g->actors[num].name;
                        for (size_t k = 0; nm[k] && out + 1 < dst_sz; ++k) dst[out++] = nm[k];
                    } else if (c == 'V' || c == 'v') {
                        char nbuf[32];
                        snprintf(nbuf, sizeof(nbuf), "%d", rpg_game_get_var(g, num));
                        for (size_t k = 0; nbuf[k] && out + 1 < dst_sz; ++k) dst[out++] = nbuf[k];
                    }
                    i = (size_t)(rb - src) + 1;
                    continue;
                }
            }
        }
        dst[out++] = src[i++];
    }
    dst[out] = '\0';
}

static void skip_branch(RpgInterpFrame *fr, int indent) {
    while (fr->index + 1 < fr->cmd_count && fr->cmds[fr->index + 1].indent > indent) {
        fr->index++;
    }
}

static bool eval_condition(const RpgGame *g, const RpgInterpreter *it, const RpgCmd *cmd, const RpgInput *in) {
    int type = rpg_cmd_int(cmd, 0, 0);
    switch (type) {
        case 0: /* Switch */
            return rpg_game_get_switch(g, rpg_cmd_int(cmd, 1, 0)) == (rpg_cmd_int(cmd, 2, 0) == 0);
        case 1: { /* Variable */
            int v1 = rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 0));
            int v2 = (rpg_cmd_int(cmd, 2, 0) == 0) ? rpg_cmd_int(cmd, 3, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 3, 0));
            int op = rpg_cmd_int(cmd, 4, 0);
            switch (op) {
                case 0: return v1 == v2;
                case 1: return v1 >= v2;
                case 2: return v1 <= v2;
                case 3: return v1 > v2;
                case 4: return v1 < v2;
                case 5: return v1 != v2;
                default: return false;
            }
        }
        case 2: { /* Self Switch */
            const char *ch = rpg_cmd_str(cmd, 1, "A");
            bool want = rpg_cmd_int(cmd, 2, 0) == 0;
            return rpg_game_get_self_switch(g, g->map ? g->map->id : 0, it->event_id, ch[0]) == want;
        }
        case 4: { /* Actor */
            int aid = rpg_cmd_int(cmd, 1, 0);
            int sub = rpg_cmd_int(cmd, 2, 0);
            if (aid <= 0 || aid >= RPG_MAX_ACTORS) return false;
            if (sub == 0) return rpg_game_party_has_actor(g, aid);
            if (sub == 1) return strcmp(g->actors[aid].name, rpg_cmd_str(cmd, 3, "")) == 0;
            if (sub == 2) return g->actors[aid].class_id == rpg_cmd_int(cmd, 3, 0);
            if (sub == 3) return rpg_actor_has_skill(g, aid, rpg_cmd_int(cmd, 3, 0));
            if (sub == 4) return g->actors[aid].equips[0] == rpg_cmd_int(cmd, 3, 0);
            if (sub == 5) {
                int arm = rpg_cmd_int(cmd, 3, 0);
                for (int s = 1; s < 5; ++s) if (g->actors[aid].equips[s] == arm) return true;
                return false;
            }
            if (sub == 6) return rpg_actor_has_state(g, aid, rpg_cmd_int(cmd, 3, 0));
            return false;
        }
        case 6: { /* Character facing */
            int cid = rpg_cmd_int(cmd, 1, -1);
            int want_dir = rpg_cmd_int(cmd, 2, 2);
            int cur_dir = 2;
            if (cid == -1) cur_dir = g->player.direction;
            else {
                int eid = (cid == 0) ? it->event_id : cid;
                if (g->map && eid > 0 && eid <= g->map->max_event_id) cur_dir = g->ev_states[eid].direction;
            }
            return cur_dir == want_dir;
        }
        case 7: /* Gold */
            return g->gold >= rpg_cmd_int(cmd, 1, 0);
        case 8: { /* Item */
            int iid = rpg_cmd_int(cmd, 1, 0);
            return (iid > 0 && iid < RPG_MAX_ITEMS && g->items[iid] > 0);
        }
        case 9: { /* Weapon */
            int wid = rpg_cmd_int(cmd, 1, 0);
            if (wid > 0 && wid < RPG_MAX_WEAPONS && g->weapons[wid] > 0) return true;
            if (rpg_cmd_bool(cmd, 2, false)) {
                for (int i = 0; i < g->party_count; ++i) {
                    int aid = g->party[i];
                    if (aid > 0 && aid < RPG_MAX_ACTORS && g->actors[aid].equips[0] == wid) return true;
                }
            }
            return false;
        }
        case 10: { /* Armor */
            int arid = rpg_cmd_int(cmd, 1, 0);
            if (arid > 0 && arid < RPG_MAX_ARMORS && g->armors[arid] > 0) return true;
            if (rpg_cmd_bool(cmd, 2, false)) {
                for (int i = 0; i < g->party_count; ++i) {
                    int aid = g->party[i];
                    if (aid > 0 && aid < RPG_MAX_ACTORS) {
                        for (int s = 1; s < 5; ++s) if (g->actors[aid].equips[s] == arid) return true;
                    }
                }
            }
            return false;
        }
        case 11: { /* Button pressed */
            const char *bn = rpg_cmd_str(cmd, 1, "");
            if (strcmp(bn, "ok") == 0) return rpg_input_down(in, RPG_BTN_OK);
            if (strcmp(bn, "cancel") == 0) return rpg_input_down(in, RPG_BTN_CANCEL);
            if (strcmp(bn, "shift") == 0) return rpg_input_down(in, RPG_BTN_DASH);
            if (strcmp(bn, "up") == 0) return rpg_input_down(in, RPG_BTN_UP);
            if (strcmp(bn, "down") == 0) return rpg_input_down(in, RPG_BTN_DOWN);
            if (strcmp(bn, "left") == 0) return rpg_input_down(in, RPG_BTN_LEFT);
            if (strcmp(bn, "right") == 0) return rpg_input_down(in, RPG_BTN_RIGHT);
            return false;
        }
        default:
            return false;
    }
}

static bool start_forced_move_route(RpgGame *g, RpgInterpreter *it, int cid, yyjson_val *route) {
    if (!route) return false;
    yyjson_val *list = yyjson_obj_get(route, "list");
    if (!list || !yyjson_is_arr(list)) return false;

    int eid = (cid == 0) ? it->event_id : cid;
    bool is_player = (cid == -1);
    RpgMoveRouteState *dst = NULL;
    if (is_player) {
        dst = &g->player.route;
    } else if (g->map && eid > 0 && eid <= g->map->max_event_id) {
        dst = &g->ev_states[eid].route;
    }
    if (!dst) return false;

    yyjson_val *rep = yyjson_obj_get(route, "repeat");
    yyjson_val *skp = yyjson_obj_get(route, "skippable");
    yyjson_val *wt  = yyjson_obj_get(route, "wait");

    memset(dst, 0, sizeof(*dst));
    dst->list = list;
    dst->index = 0;
    dst->active = true;
    dst->forcing = true;
    dst->repeat = rep ? yyjson_get_bool(rep) : false;
    dst->skippable = skp ? yyjson_get_bool(skp) : false;

    /* Execute non-blocking leading commands immediately if character is stationary */
    CharView cv = is_player ? view_player(g) : view_event(&g->ev_states[eid]);
    if (!char_is_moving(&cv)) {
        char_process_move_route(g, &cv);
    }

    if (wt && yyjson_get_bool(wt) && dst->active) {
        it->wait_route_char_id = is_player ? -1 : eid;
        return true;
    }
    return false;
}

void rpg_interp_update(RpgGame *g, RpgInterpreter *it, const RpgInput *in) {
    if (!it->active) return;

    if (it->wait_for_battle) {
        if (g->battle.active) return;
        it->wait_for_battle = false;
        if (it->depth > 0) {
            RpgInterpFrame *fr = &it->stack[it->depth - 1];
            int ind = (fr->index > 0 && fr->index <= fr->cmd_count) ? fr->cmds[fr->index - 1].indent : 0;
            if (ind >= 0 && ind < 32) fr->branch[ind] = g->battle.result;
        }
    }

    if (it->wait_route_char_id != 0) {
        bool still_forcing = false;
        if (it->wait_route_char_id == -1) {
            still_forcing = g->player.route.forcing && g->player.route.active;
        } else if (g->map && it->wait_route_char_id > 0 && it->wait_route_char_id <= g->map->max_event_id) {
            const RpgEventState *es = &g->ev_states[it->wait_route_char_id];
            still_forcing = es->route.forcing && es->route.active;
        }
        if (still_forcing) return;
        it->wait_route_char_id = 0;
    }

    if (it->wait_for_message) {
        if (g->msg.active) return;
        it->wait_for_message = false;
        if (g->msg.choice_done && it->depth > 0) {
            RpgInterpFrame *fr = &it->stack[it->depth - 1];
            int ind = (fr->index > 0 && fr->index <= fr->cmd_count) ? fr->cmds[fr->index - 1].indent : 0;
            if (ind >= 0 && ind < 32) fr->branch[ind] = g->msg.choice_result;
            g->msg.choice_done = false;
        }
    }

    if (it->wait_count > 0) {
        it->wait_count--;
        return;
    }

    /* Cap instructions per frame so infinite loops can't freeze the engine */
    for (int step = 0; step < 256 && it->active; ++step) {
        if (it->depth <= 0) { it->active = false; return; }
        RpgInterpFrame *fr = &it->stack[it->depth - 1];
        if (!fr->cmds || fr->index >= fr->cmd_count) {
            it->depth--;
            if (it->depth <= 0) it->active = false;
            continue;
        }

        const RpgCmd *cmd = &fr->cmds[fr->index];
        int code = cmd->code;
        int indent = cmd->indent;
        fr->index++;

        switch (code) {
            case 0: /* End of list / block */
                break;

            case 101: { /* Show Text */
                memset(&g->msg, 0, sizeof(g->msg));
                snprintf(g->msg.face_name, sizeof(g->msg.face_name), "%s", rpg_cmd_str(cmd, 0, ""));
                g->msg.face_index = rpg_cmd_int(cmd, 1, 0);
                g->msg.background = rpg_cmd_int(cmd, 2, 0);
                g->msg.position = rpg_cmd_int(cmd, 3, 2);
                while (fr->index < fr->cmd_count && fr->cmds[fr->index].code == 401) {
                    if (g->msg.line_count < 4) {
                        format_mv_text(g, rpg_cmd_str(&fr->cmds[fr->index], 0, ""),
                                       g->msg.lines[g->msg.line_count], sizeof(g->msg.lines[0]));
                        g->msg.line_count++;
                    }
                    fr->index++;
                }
                g->msg.active = true;
                /* If Show Choices (102) immediately follows, attach it to the same message! */
                if (fr->index < fr->cmd_count && fr->cmds[fr->index].code == 102) {
                    const RpgCmd *ch = &fr->cmds[fr->index];
                    fr->index++;
                    yyjson_val *arr = ch->params ? yyjson_arr_get(ch->params, 0) : NULL;
                    if (arr && yyjson_is_arr(arr)) {
                        size_t ci, cm;
                        yyjson_val *cv;
                        yyjson_arr_foreach(arr, ci, cm, cv) {
                            if (g->msg.choice_count < RPG_MAX_CHOICES && yyjson_is_str(cv)) {
                                format_mv_text(g, yyjson_get_str(cv),
                                               g->msg.choices[g->msg.choice_count], sizeof(g->msg.choices[0]));
                                g->msg.choice_count++;
                            }
                        }
                    }
                    g->msg.choice_cancel_type = rpg_cmd_int(ch, 1, -1);
                    g->msg.choice_index = rpg_cmd_int(ch, 2, 0);
                    if (g->msg.choice_index < 0 || g->msg.choice_index >= g->msg.choice_count) g->msg.choice_index = 0;
                    g->msg.has_choices = g->msg.choice_count > 0;
                }
                it->wait_for_message = true;
                return;
            }

            case 102: { /* Standalone Show Choices */
                memset(&g->msg, 0, sizeof(g->msg));
                yyjson_val *arr = cmd->params ? yyjson_arr_get(cmd->params, 0) : NULL;
                if (arr && yyjson_is_arr(arr)) {
                    size_t ci, cm;
                    yyjson_val *cv;
                    yyjson_arr_foreach(arr, ci, cm, cv) {
                        if (g->msg.choice_count < RPG_MAX_CHOICES && yyjson_is_str(cv)) {
                            format_mv_text(g, yyjson_get_str(cv),
                                           g->msg.choices[g->msg.choice_count], sizeof(g->msg.choices[0]));
                            g->msg.choice_count++;
                        }
                    }
                }
                g->msg.choice_cancel_type = rpg_cmd_int(cmd, 1, -1);
                g->msg.choice_index = rpg_cmd_int(cmd, 2, 0);
                if (g->msg.choice_index < 0 || g->msg.choice_index >= g->msg.choice_count) g->msg.choice_index = 0;
                g->msg.has_choices = g->msg.choice_count > 0;
                g->msg.active = g->msg.has_choices;
                it->wait_for_message = g->msg.active;
                return;
            }

            case 402: { /* When [Choice] */
                int want = rpg_cmd_int(cmd, 0, 0);
                if (indent >= 0 && indent < 32 && fr->branch[indent] != want) {
                    fr->index--;
                    skip_branch(fr, indent);
                    fr->index++;
                }
                break;
            }

            case 403: { /* When Cancel */
                if (indent >= 0 && indent < 32 && fr->branch[indent] != -2) {
                    fr->index--;
                    skip_branch(fr, indent);
                    fr->index++;
                }
                break;
            }

            case 111: { /* Conditional Branch */
                bool res = eval_condition(g, it, cmd, in);
                if (indent >= 0 && indent < 32) fr->branch[indent] = res ? 1 : 0;
                if (!res) {
                    fr->index--;
                    skip_branch(fr, indent);
                    fr->index++;
                }
                break;
            }

            case 411: { /* Else */
                if (indent >= 0 && indent < 32 && fr->branch[indent] != 0) {
                    fr->index--;
                    skip_branch(fr, indent);
                    fr->index++;
                }
                break;
            }

            case 113: { /* Break Loop */
                while (fr->index < fr->cmd_count) {
                    if (fr->cmds[fr->index].code == 413 && fr->cmds[fr->index].indent < indent) {
                        fr->index++;
                        break;
                    }
                    fr->index++;
                }
                break;
            }

            case 413: { /* Repeat Above */
                int idx = fr->index - 2;
                while (idx >= 0) {
                    if (fr->cmds[idx].code == 112 && fr->cmds[idx].indent == indent) {
                        fr->index = idx + 1;
                        break;
                    }
                    idx--;
                }
                break;
            }

            case 115: /* Exit Event Processing */
                fr->index = fr->cmd_count;
                break;

            case 117: { /* Call Common Event */
                int cid = rpg_cmd_int(cmd, 0, 0);
                const RpgCommonEventData *ce = rpg_data_get_common_event(&g->db, cid);
                if (ce && ce->cmds && ce->cmd_count > 0 && it->depth < RPG_INTERP_DEPTH) {
                    RpgInterpFrame *nf = &it->stack[it->depth++];
                    memset(nf, 0, sizeof(*nf));
                    nf->cmds = ce->cmds;
                    nf->cmd_count = ce->cmd_count;
                    nf->index = 0;
                }
                break;
            }

            case 119: { /* Jump to Label */
                const char *lbl = rpg_cmd_str(cmd, 0, "");
                for (int k = 0; k < fr->cmd_count; ++k) {
                    if (fr->cmds[k].code == 118 && strcmp(rpg_cmd_str(&fr->cmds[k], 0, ""), lbl) == 0) {
                        fr->index = k + 1;
                        break;
                    }
                }
                break;
            }

            case 121: { /* Control Switches */
                int s0 = rpg_cmd_int(cmd, 0, 0), s1 = rpg_cmd_int(cmd, 1, 0);
                bool val = rpg_cmd_int(cmd, 2, 0) == 0;
                for (int s = s0; s <= s1; ++s) rpg_game_set_switch(g, s, val);
                break;
            }

            case 122: { /* Control Variables */
                int v0 = rpg_cmd_int(cmd, 0, 0), v1 = rpg_cmd_int(cmd, 1, 0);
                int op = rpg_cmd_int(cmd, 2, 0);
                int operand_type = rpg_cmd_int(cmd, 3, 0);
                int val = 0;
                if (operand_type == 0) val = rpg_cmd_int(cmd, 4, 0);
                else if (operand_type == 1) val = rpg_game_get_var(g, rpg_cmd_int(cmd, 4, 0));
                else if (operand_type == 2) {
                    int lo = rpg_cmd_int(cmd, 4, 0), hi = rpg_cmd_int(cmd, 5, 0);
                    val = (hi > lo) ? (lo + (rand() % (hi - lo + 1))) : lo;
                } else if (operand_type == 3) {
                    int dt = rpg_cmd_int(cmd, 4, 0), p1 = rpg_cmd_int(cmd, 5, 0), p2 = rpg_cmd_int(cmd, 6, 0);
                    if (dt == 0) { /* Item */
                        val = (p1 > 0 && p1 < RPG_MAX_ITEMS) ? g->items[p1] : 0;
                    } else if (dt == 1) { /* Weapon */
                        val = (p1 > 0 && p1 < RPG_MAX_WEAPONS) ? g->weapons[p1] : 0;
                    } else if (dt == 2) { /* Armor */
                        val = (p1 > 0 && p1 < RPG_MAX_ARMORS) ? g->armors[p1] : 0;
                    } else if (dt == 3) { /* Actor */
                        if (p1 > 0 && p1 < RPG_MAX_ACTORS) {
                            const RpgActorState *a = &g->actors[p1];
                            switch (p2) {
                                case 0: val = a->level; break;
                                case 1: val = a->exp; break;
                                case 2: val = a->hp; break;
                                case 3: val = a->mp; break;
                                case 4: case 5: case 6: case 7:
                                case 8: case 9: case 10: case 11:
                                    val = rpg_actor_param(g, p1, p2 - 4);
                                    break;
                                default: val = 0; break;
                            }
                        }
                    } else if (dt == 4) { /* Enemy */
                        if (p1 >= 0 && p1 < g->battle.enemy_count) {
                            const RpgBattleEnemy *e = &g->battle.enemies[p1];
                            const RpgEnemyData *ed = (e->enemy_id > 0 && e->enemy_id < g->db.enemy_count) ? &g->db.enemies[e->enemy_id] : NULL;
                            if (p2 == 0) val = e->hp;
                            else if (p2 == 1) val = e->mp;
                            else if (ed && p2 >= 2 && p2 <= 9) val = ed->params[p2 - 2];
                        }
                    } else if (dt == 5) { /* Character */
                        int eid = (p1 == 0) ? it->event_id : p1;
                        if (p1 == -1) {
                            if (p2 == 0) val = g->player.x;
                            else if (p2 == 1) val = g->player.y;
                            else if (p2 == 2) val = g->player.direction;
                            else if (p2 == 3) val = (int)((g->player.real_x - g->display_x) * 48.0f + 24.0f);
                            else if (p2 == 4) val = (int)((g->player.real_y - g->display_y) * 48.0f + 48.0f);
                        } else if (g->map && eid > 0 && eid <= g->map->max_event_id) {
                            if (p2 == 0) val = g->ev_states[eid].x;
                            else if (p2 == 1) val = g->ev_states[eid].y;
                            else if (p2 == 2) val = g->ev_states[eid].direction;
                            else if (p2 == 3) val = (int)((g->ev_states[eid].real_x - g->display_x) * 48.0f + 24.0f);
                            else if (p2 == 4) val = (int)((g->ev_states[eid].real_y - g->display_y) * 48.0f + 48.0f);
                        }
                    } else if (dt == 6) { /* Party */
                        val = (p1 >= 0 && p1 < g->party_count) ? g->party[p1] : 0;
                    } else if (dt == 7) { /* Other */
                        if (p1 == 0 && g->map) val = g->map->id;
                        else if (p1 == 1) val = g->party_count;
                        else if (p1 == 2) val = g->gold;
                        else if (p1 == 4) val = (int)(g->frame_count / 60);
                    }
                }
                for (int v = v0; v <= v1; ++v) {
                    int cur = rpg_game_get_var(g, v);
                    switch (op) {
                        case 0: cur = val; break;
                        case 1: cur += val; break;
                        case 2: cur -= val; break;
                        case 3: cur *= val; break;
                        case 4: if (val != 0) cur /= val; break;
                        case 5: if (val != 0) cur %= val; break;
                    }
                    rpg_game_set_var(g, v, cur);
                }
                break;
            }

            case 123: { /* Control Self Switch */
                const char *ch = rpg_cmd_str(cmd, 0, "A");
                bool val = rpg_cmd_int(cmd, 1, 0) == 0;
                if (g->map && it->event_id > 0) {
                    rpg_game_set_self_switch(g, g->map->id, it->event_id, ch[0], val);
                }
                break;
            }

            case 125: { /* Change Gold */
                int op = rpg_cmd_int(cmd, 0, 0);
                int v = (rpg_cmd_int(cmd, 1, 0) == 0) ? rpg_cmd_int(cmd, 2, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 2, 0));
                g->gold += (op == 0) ? v : -v;
                if (g->gold < 0) g->gold = 0;
                break;
            }

            case 126: { /* Change Items */
                int iid = rpg_cmd_int(cmd, 0, 0);
                int op = rpg_cmd_int(cmd, 1, 0);
                int v = (rpg_cmd_int(cmd, 2, 0) == 0) ? rpg_cmd_int(cmd, 3, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 3, 0));
                if (iid > 0 && iid < RPG_MAX_ITEMS) {
                    g->items[iid] = (int16_t)(g->items[iid] + ((op == 0) ? v : -v));
                    if (g->items[iid] < 0) g->items[iid] = 0;
                    g->map_needs_refresh = true;
                }
                break;
            }

            case 127: { /* Change Weapons */
                int wid = rpg_cmd_int(cmd, 0, 0);
                int op = rpg_cmd_int(cmd, 1, 0);
                int v = (rpg_cmd_int(cmd, 2, 0) == 0) ? rpg_cmd_int(cmd, 3, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 3, 0));
                if (wid > 0 && wid < RPG_MAX_WEAPONS) {
                    g->weapons[wid] = (int16_t)(g->weapons[wid] + ((op == 0) ? v : -v));
                    if (g->weapons[wid] < 0) g->weapons[wid] = 0;
                    g->map_needs_refresh = true;
                }
                break;
            }

            case 128: { /* Change Armors */
                int arid = rpg_cmd_int(cmd, 0, 0);
                int op = rpg_cmd_int(cmd, 1, 0);
                int v = (rpg_cmd_int(cmd, 2, 0) == 0) ? rpg_cmd_int(cmd, 3, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 3, 0));
                if (arid > 0 && arid < RPG_MAX_ARMORS) {
                    g->armors[arid] = (int16_t)(g->armors[arid] + ((op == 0) ? v : -v));
                    if (g->armors[arid] < 0) g->armors[arid] = 0;
                    g->map_needs_refresh = true;
                }
                break;
            }

            case 129: { /* Change Party Member */
                int aid = rpg_cmd_int(cmd, 0, 0);
                int op = rpg_cmd_int(cmd, 1, 0);
                if (op == 0 && !rpg_game_party_has_actor(g, aid) && g->party_count < 8) {
                    g->party[g->party_count++] = aid;
                } else if (op == 1) {
                    for (int k = 0; k < g->party_count; ++k) {
                        if (g->party[k] == aid) {
                            memmove(&g->party[k], &g->party[k + 1], (size_t)(g->party_count - k - 1) * sizeof(int));
                            g->party_count--;
                            break;
                        }
                    }
                }
                if (g->party_count > 0 && g->party[0] > 0 && g->party[0] < RPG_MAX_ACTORS) {
                    snprintf(g->player.char_name, sizeof(g->player.char_name), "%s", g->actors[g->party[0]].char_name);
                    g->player.char_index = g->actors[g->party[0]].char_index;
                }
                g->map_needs_refresh = true;
                break;
            }

            case 135: /* Change Menu Access */
                g->menu_enabled = (rpg_cmd_int(cmd, 0, 1) != 0);
                break;

            case 201: { /* Transfer Player */
                int mode = rpg_cmd_int(cmd, 0, 0);
                int mid = (mode == 0) ? rpg_cmd_int(cmd, 1, 1) : rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 1));
                int tx  = (mode == 0) ? rpg_cmd_int(cmd, 2, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 2, 0));
                int ty  = (mode == 0) ? rpg_cmd_int(cmd, 3, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 3, 0));
                int dir = rpg_cmd_int(cmd, 4, 0);
                g->transfer_pending = true;
                g->transfer_map_id = mid;
                g->transfer_x = tx;
                g->transfer_y = ty;
                g->transfer_dir = dir;
                return;
            }

            case 203: { /* Set Event Location */
                int cid = rpg_cmd_int(cmd, 0, 0);
                int eid = (cid == 0) ? it->event_id : cid;
                int mode = rpg_cmd_int(cmd, 1, 0);
                if (g->map && eid > 0 && eid <= g->map->max_event_id) {
                    RpgEventState *es = &g->ev_states[eid];
                    if (mode == 0) {
                        es->x = rpg_cmd_int(cmd, 2, es->x);
                        es->y = rpg_cmd_int(cmd, 3, es->y);
                    } else if (mode == 1) {
                        es->x = rpg_game_get_var(g, rpg_cmd_int(cmd, 2, 0));
                        es->y = rpg_game_get_var(g, rpg_cmd_int(cmd, 3, 0));
                    }
                    es->real_x = (float)es->x;
                    es->real_y = (float)es->y;
                    int d = rpg_cmd_int(cmd, 4, 0);
                    if (d > 0) es->direction = d;
                }
                break;
            }

            case 205: /* Set Move Route */
                if (start_forced_move_route(g, it, rpg_cmd_int(cmd, 0, 0),
                                            cmd->params ? yyjson_arr_get(cmd->params, 1) : NULL)) {
                    return;
                }
                break;

            case 211: /* Change Transparency */
                g->player.transparent = (rpg_cmd_int(cmd, 0, 0) == 0);
                break;

            case 214: /* Erase Event */
                if (g->map && it->event_id > 0 && it->event_id <= g->map->max_event_id) {
                    g->ev_states[it->event_id].erased = true;
                    g->map_needs_refresh = true;
                }
                break;

            case 221: /* Fadeout Screen */
                g->fade_target = 255.0f;
                g->fade_speed = 11;
                it->wait_count = 24;
                return;

            case 222: /* Fadein Screen */
                g->fade_target = 0.0f;
                g->fade_speed = 11;
                it->wait_count = 24;
                return;

            case 223: { /* Tint Screen */
                yyjson_val *arr = cmd->params ? yyjson_arr_get(cmd->params, 0) : NULL;
                if (arr && yyjson_is_arr(arr)) {
                    for (size_t k = 0; k < 4; ++k) {
                        yyjson_val *tv = yyjson_arr_get(arr, k);
                        g->tone_target[k] = tv ? (float)yyjson_get_num(tv) : 0.0f;
                    }
                }
                int dur = rpg_cmd_int(cmd, 1, 0);
                if (dur <= 0) {
                    memcpy(g->tone, g->tone_target, sizeof(g->tone));
                    g->tone_duration = 0;
                } else {
                    g->tone_duration = dur;
                }
                if (rpg_cmd_bool(cmd, 2, false) && dur > 0) {
                    it->wait_count = dur;
                    return;
                }
                break;
            }

            case 224: { /* Flash Screen */
                yyjson_val *arr = cmd->params ? yyjson_arr_get(cmd->params, 0) : NULL;
                if (arr && yyjson_is_arr(arr)) {
                    yyjson_val *r = yyjson_arr_get(arr, 0);
                    yyjson_val *gr = yyjson_arr_get(arr, 1);
                    yyjson_val *b = yyjson_arr_get(arr, 2);
                    yyjson_val *a = yyjson_arr_get(arr, 3);
                    g->flash_r = r ? (uint8_t)yyjson_get_num(r) : 255;
                    g->flash_g = gr ? (uint8_t)yyjson_get_num(gr) : 255;
                    g->flash_b = b ? (uint8_t)yyjson_get_num(b) : 255;
                    g->flash_alpha = a ? (float)yyjson_get_num(a) : 170.0f;
                }
                int dur = rpg_cmd_int(cmd, 1, 1);
                g->flash_duration = dur > 0 ? dur : 1;
                if (rpg_cmd_bool(cmd, 2, false) && dur > 0) {
                    it->wait_count = dur;
                    return;
                }
                break;
            }

            case 225: { /* Shake Screen */
                g->shake_power = (float)rpg_cmd_int(cmd, 0, 5);
                g->shake_speed = (float)rpg_cmd_int(cmd, 1, 5);
                int dur = rpg_cmd_int(cmd, 2, 1);
                g->shake_duration = dur > 0 ? dur : 1;
                if (g->shake_dir == 0) g->shake_dir = 1;
                if (rpg_cmd_bool(cmd, 3, false) && dur > 0) {
                    it->wait_count = dur;
                    return;
                }
                break;
            }

            case 230: /* Wait */
                it->wait_count = rpg_cmd_int(cmd, 0, 1);
                return;

            case 231: { /* Show Picture */
                int pid = rpg_cmd_int(cmd, 0, 1);
                if (pid >= 1 && pid <= RPG_MAX_PICTURES) {
                    RpgPicture *p = &g->pictures[pid];
                    p->active = true;
                    snprintf(p->name, sizeof(p->name), "%s", rpg_cmd_str(cmd, 1, ""));
                    p->origin = rpg_cmd_int(cmd, 2, 0);
                    int mode = rpg_cmd_int(cmd, 3, 0);
                    p->x = (float)((mode == 0) ? rpg_cmd_int(cmd, 4, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 4, 0)));
                    p->y = (float)((mode == 0) ? rpg_cmd_int(cmd, 5, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 5, 0)));
                    p->scale_x = (float)rpg_cmd_int(cmd, 6, 100) / 100.0f;
                    p->scale_y = (float)rpg_cmd_int(cmd, 7, 100) / 100.0f;
                    p->opacity = (float)rpg_cmd_int(cmd, 8, 255);
                    p->blend_mode = rpg_cmd_int(cmd, 9, 0);
                    p->move_duration = 0;
                }
                break;
            }

            case 232: { /* Move Picture */
                int pid = rpg_cmd_int(cmd, 0, 1);
                if (pid >= 1 && pid <= RPG_MAX_PICTURES && g->pictures[pid].active) {
                    RpgPicture *p = &g->pictures[pid];
                    int mode = rpg_cmd_int(cmd, 3, 0);
                    p->target_x = (float)((mode == 0) ? rpg_cmd_int(cmd, 4, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 4, 0)));
                    p->target_y = (float)((mode == 0) ? rpg_cmd_int(cmd, 5, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 5, 0)));
                    p->target_sx = (float)rpg_cmd_int(cmd, 6, 100) / 100.0f;
                    p->target_sy = (float)rpg_cmd_int(cmd, 7, 100) / 100.0f;
                    p->target_op = (float)rpg_cmd_int(cmd, 8, 255);
                    p->blend_mode = rpg_cmd_int(cmd, 9, p->blend_mode);
                    p->move_duration = rpg_cmd_int(cmd, 10, 1);
                    if (rpg_cmd_bool(cmd, 11, false)) {
                        it->wait_count = p->move_duration;
                        return;
                    }
                }
                break;
            }

            case 235: { /* Erase Picture */
                int pid = rpg_cmd_int(cmd, 0, 1);
                if (pid >= 1 && pid <= RPG_MAX_PICTURES) g->pictures[pid].active = false;
                break;
            }

            case 301: { /* Battle Processing */
                int mode = rpg_cmd_int(cmd, 0, 0);
                int tid = (mode == 0) ? rpg_cmd_int(cmd, 1, 1) : rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 1));
                bool can_esc = rpg_cmd_bool(cmd, 2, true);
                bool can_lose = rpg_cmd_bool(cmd, 3, false);
                if (rpg_battle_start(g, tid, can_esc, can_lose)) {
                    it->wait_for_battle = true;
                    return;
                }
                break;
            }

            case 601: { /* If Win */
                if (indent >= 0 && indent < 32 && fr->branch[indent] != 0) {
                    fr->index--; skip_branch(fr, indent); fr->index++;
                }
                break;
            }

            case 602: { /* If Escape */
                if (indent >= 0 && indent < 32 && fr->branch[indent] != 1) {
                    fr->index--; skip_branch(fr, indent); fr->index++;
                }
                break;
            }

            case 603: { /* If Lose */
                if (indent >= 0 && indent < 32 && fr->branch[indent] != 2) {
                    fr->index--; skip_branch(fr, indent); fr->index++;
                }
                break;
            }

            case 303: { /* Name Input Processing */
                int aid = rpg_cmd_int(cmd, 0, 1);
                g->name_actor_id = aid;
                g->name_max_len = rpg_cmd_int(cmd, 1, 12);
                snprintf(g->name_buf, sizeof(g->name_buf), "%s",
                         (aid > 0 && aid < RPG_MAX_ACTORS && g->actors[aid].name[0]) ? g->actors[aid].name : "Cahara");
                g->scene = RPG_SCENE_NAME;
                return;
            }

            case 311: { /* Change HP */
                int mode = rpg_cmd_int(cmd, 0, 0);
                int aid = (mode == 0) ? rpg_cmd_int(cmd, 1, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 0));
                int op = rpg_cmd_int(cmd, 2, 0);
                int v = (rpg_cmd_int(cmd, 3, 0) == 0) ? rpg_cmd_int(cmd, 4, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 4, 0));
                bool allow_death = rpg_cmd_bool(cmd, 5, false);
                int delta = (op == 0) ? v : -v;
                if (aid == 0) {
                    for (int i = 0; i < g->party_count; ++i) rpg_actor_change_hp(g, g->party[i], delta, allow_death);
                } else {
                    rpg_actor_change_hp(g, aid, delta, allow_death);
                }
                break;
            }

            case 312: { /* Change MP */
                int mode = rpg_cmd_int(cmd, 0, 0);
                int aid = (mode == 0) ? rpg_cmd_int(cmd, 1, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 0));
                int op = rpg_cmd_int(cmd, 2, 0);
                int v = (rpg_cmd_int(cmd, 3, 0) == 0) ? rpg_cmd_int(cmd, 4, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 4, 0));
                int delta = (op == 0) ? v : -v;
                if (aid == 0) {
                    for (int i = 0; i < g->party_count; ++i) rpg_actor_change_mp(g, g->party[i], delta);
                } else {
                    rpg_actor_change_mp(g, aid, delta);
                }
                break;
            }

            case 313: { /* Change State */
                int mode = rpg_cmd_int(cmd, 0, 0);
                int aid = (mode == 0) ? rpg_cmd_int(cmd, 1, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 0));
                int op = rpg_cmd_int(cmd, 2, 0);
                int sid = rpg_cmd_int(cmd, 3, 0);
                if (aid == 0) {
                    for (int i = 0; i < g->party_count; ++i) {
                        if (op == 0) rpg_actor_add_state(g, g->party[i], sid);
                        else rpg_actor_remove_state(g, g->party[i], sid);
                    }
                } else {
                    if (op == 0) rpg_actor_add_state(g, aid, sid);
                    else rpg_actor_remove_state(g, aid, sid);
                }
                break;
            }

            case 314: { /* Recover All */
                int mode = rpg_cmd_int(cmd, 0, 0);
                int aid = (mode == 0) ? rpg_cmd_int(cmd, 1, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 0));
                if (aid == 0) {
                    for (int i = 0; i < g->party_count; ++i) rpg_actor_recover_all(g, g->party[i]);
                } else {
                    rpg_actor_recover_all(g, aid);
                }
                break;
            }

            case 315: { /* Change EXP (used by Fear & Hunger for Hunger!) */
                int mode = rpg_cmd_int(cmd, 0, 0);
                int aid = (mode == 0) ? rpg_cmd_int(cmd, 1, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 0));
                int op = rpg_cmd_int(cmd, 2, 0);
                int v = (rpg_cmd_int(cmd, 3, 0) == 0) ? rpg_cmd_int(cmd, 4, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 4, 0));
                int delta = (op == 0) ? v : -v;
                if (aid == 0) {
                    for (int i = 0; i < g->party_count; ++i) {
                        int id = g->party[i];
                        if (id > 0 && id < RPG_MAX_ACTORS) {
                            g->actors[id].exp += delta;
                            if (g->actors[id].exp < 0) g->actors[id].exp = 0;
                        }
                    }
                } else if (aid > 0 && aid < RPG_MAX_ACTORS) {
                    g->actors[aid].exp += delta;
                    if (g->actors[aid].exp < 0) g->actors[aid].exp = 0;
                }
                break;
            }

            case 316: { /* Change Level */
                int mode = rpg_cmd_int(cmd, 0, 0);
                int aid = (mode == 0) ? rpg_cmd_int(cmd, 1, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 0));
                int op = rpg_cmd_int(cmd, 2, 0);
                int v = (rpg_cmd_int(cmd, 3, 0) == 0) ? rpg_cmd_int(cmd, 4, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 4, 0));
                int delta = (op == 0) ? v : -v;
                if (aid > 0 && aid < RPG_MAX_ACTORS) {
                    g->actors[aid].level += delta;
                    if (g->actors[aid].level < 1) g->actors[aid].level = 1;
                    if (g->actors[aid].level > 99) g->actors[aid].level = 99;
                }
                break;
            }

            case 318: { /* Change Skill */
                int mode = rpg_cmd_int(cmd, 0, 0);
                int aid = (mode == 0) ? rpg_cmd_int(cmd, 1, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 1, 0));
                int op = rpg_cmd_int(cmd, 2, 0);
                int skid = rpg_cmd_int(cmd, 3, 0);
                if (aid == 0) {
                    for (int i = 0; i < g->party_count; ++i) {
                        if (op == 0) rpg_actor_learn_skill(g, g->party[i], skid);
                        else rpg_actor_forget_skill(g, g->party[i], skid);
                    }
                } else {
                    if (op == 0) rpg_actor_learn_skill(g, aid, skid);
                    else rpg_actor_forget_skill(g, aid, skid);
                }
                break;
            }

            case 319: { /* Change Equipment */
                int aid = rpg_cmd_int(cmd, 0, 1);
                int etype = rpg_cmd_int(cmd, 1, 1);
                int iid = rpg_cmd_int(cmd, 2, 0);
                if (etype >= 1 && etype <= 5) {
                    rpg_actor_change_equip(g, aid, etype - 1, iid);
                }
                break;
            }

            case 322: { /* Change Actor Images */
                int aid = rpg_cmd_int(cmd, 0, 1);
                if (aid > 0 && aid < RPG_MAX_ACTORS) {
                    snprintf(g->actors[aid].char_name, sizeof(g->actors[aid].char_name), "%s", rpg_cmd_str(cmd, 1, ""));
                    g->actors[aid].char_index = rpg_cmd_int(cmd, 2, 0);
                    snprintf(g->actors[aid].face_name, sizeof(g->actors[aid].face_name), "%s", rpg_cmd_str(cmd, 3, ""));
                    g->actors[aid].face_index = rpg_cmd_int(cmd, 4, 0);
                    if (g->party_count > 0 && g->party[0] == aid) {
                        snprintf(g->player.char_name, sizeof(g->player.char_name), "%s", g->actors[aid].char_name);
                        g->player.char_index = g->actors[aid].char_index;
                    }
                }
                break;
            }

            case 331: { /* Change Enemy HP */
                int eidx = rpg_cmd_int(cmd, 0, -1);
                int op = rpg_cmd_int(cmd, 1, 0);
                int v = (rpg_cmd_int(cmd, 2, 0) == 0) ? rpg_cmd_int(cmd, 3, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 3, 0));
                bool allow_death = rpg_cmd_bool(cmd, 4, true);
                int delta = (op == 0) ? v : -v;
                for (int i = 0; i < g->battle.enemy_count; ++i) {
                    if (eidx >= 0 && i != eidx) continue;
                    RpgBattleEnemy *e = &g->battle.enemies[i];
                    int mhp = (e->enemy_id > 0 && e->enemy_id < g->db.enemy_count) ? g->db.enemies[e->enemy_id].params[0] : 100;
                    e->hp += delta;
                    if (e->hp > mhp) e->hp = mhp;
                    if (e->hp <= 0) {
                        if (allow_death) { e->hp = 0; e->states[1] = 1; }
                        else e->hp = 1;
                    } else e->states[1] = 0;
                }
                break;
            }

            case 332: { /* Change Enemy MP */
                int eidx = rpg_cmd_int(cmd, 0, -1);
                int op = rpg_cmd_int(cmd, 1, 0);
                int v = (rpg_cmd_int(cmd, 2, 0) == 0) ? rpg_cmd_int(cmd, 3, 0) : rpg_game_get_var(g, rpg_cmd_int(cmd, 3, 0));
                int delta = (op == 0) ? v : -v;
                for (int i = 0; i < g->battle.enemy_count; ++i) {
                    if (eidx >= 0 && i != eidx) continue;
                    g->battle.enemies[i].mp += delta;
                    if (g->battle.enemies[i].mp < 0) g->battle.enemies[i].mp = 0;
                }
                break;
            }

            case 333: { /* Change Enemy State */
                int eidx = rpg_cmd_int(cmd, 0, -1);
                int op = rpg_cmd_int(cmd, 1, 0);
                int sid = rpg_cmd_int(cmd, 2, 1);
                if (sid > 0 && sid < RPG_MAX_STATES) {
                    for (int i = 0; i < g->battle.enemy_count; ++i) {
                        if (eidx >= 0 && i != eidx) continue;
                        g->battle.enemies[i].states[sid] = (op == 0) ? 1 : 0;
                        if (op == 0 && sid == 1) g->battle.enemies[i].hp = 0;
                    }
                }
                break;
            }

            case 334: { /* Enemy Recover All */
                int eidx = rpg_cmd_int(cmd, 0, -1);
                for (int i = 0; i < g->battle.enemy_count; ++i) {
                    if (eidx >= 0 && i != eidx) continue;
                    RpgBattleEnemy *e = &g->battle.enemies[i];
                    memset(e->states, 0, sizeof(e->states));
                    if (e->enemy_id > 0 && e->enemy_id < g->db.enemy_count) {
                        e->hp = g->db.enemies[e->enemy_id].params[0];
                        e->mp = g->db.enemies[e->enemy_id].params[1];
                    }
                }
                break;
            }

            case 335: { /* Enemy Appear */
                int eidx = rpg_cmd_int(cmd, 0, 0);
                if (eidx >= 0 && eidx < g->battle.enemy_count) g->battle.enemies[eidx].hidden = false;
                break;
            }

            case 336: { /* Enemy Transform */
                int eidx = rpg_cmd_int(cmd, 0, 0);
                int new_id = rpg_cmd_int(cmd, 1, 1);
                if (eidx >= 0 && eidx < g->battle.enemy_count && new_id > 0 && new_id < g->db.enemy_count) {
                    g->battle.enemies[eidx].enemy_id = new_id;
                }
                break;
            }

            case 340: /* Abort Battle */
                if (g->battle.active) {
                    rpg_battle_end(g, 1);
                    return;
                }
                break;

            case 352: /* Open Save Screen */
                g->return_scene = RPG_SCENE_MAP;
                g->menu_list_cursor = 0;
                g->scene = RPG_SCENE_SAVE;
                return;

            case 353: /* Game Over */
                if (g->battle.active) rpg_battle_end(g, 2);
                g->scene = RPG_SCENE_GAMEOVER;
                return;

            case 354: /* Return to Title Screen */
                rpg_game_goto_title(g);
                return;

            case 355: { /* Script call (handle key Fear & Hunger scripts natively) */
                const char *s = rpg_cmd_str(cmd, 0, "");
                if (strstr(s, "SceneManager.goto(Scene_Title)")) {
                    rpg_game_goto_title(g);
                    return;
                }
                if (strstr(s, "$gamePlayer.refresh()")) {
                    if (g->party_count > 0 && g->party[0] > 0 && g->party[0] < RPG_MAX_ACTORS) {
                        snprintf(g->player.char_name, sizeof(g->player.char_name), "%s", g->actors[g->party[0]].char_name);
                        g->player.char_index = g->actors[g->party[0]].char_index;
                    }
                } else {
                    const char *ap = strstr(s, "$gameActors.actor(");
                    const char *sc = strstr(s, "setCharacterImage(");
                    if (ap && sc) {
                        int aid = atoi(ap + 18);
                        const char *q1 = strchr(sc, '\'');
                        if (!q1) q1 = strchr(sc, '"');
                        if (q1 && aid > 0 && aid < RPG_MAX_ACTORS) {
                            char qch = *q1++;
                            const char *q2 = strchr(q1, qch);
                            if (q2 && (size_t)(q2 - q1) < sizeof(g->actors[0].char_name)) {
                                size_t nlen = (size_t)(q2 - q1);
                                memcpy(g->actors[aid].char_name, q1, nlen);
                                g->actors[aid].char_name[nlen] = '\0';
                                const char *comma = strchr(q2, ',');
                                g->actors[aid].char_index = comma ? atoi(comma + 1) : 0;
                            }
                        }
                    }
                }
                break;
            }

            case 356: { /* Plugin Command (YEP_GabWindow & common F&H commands) */
                const char *s = rpg_cmd_str(cmd, 0, "");
                if (strncmp(s, "GabText ", 8) == 0) {
                    format_mv_text(g, s + 8, g->gab_pending, sizeof(g->gab_pending));
                } else if (strncmp(s, "ShowGab", 7) == 0) {
                    if (g->gab_pending[0]) {
                        snprintf(g->gab_text, sizeof(g->gab_text), "%s", g->gab_pending);
                        g->gab_timer = 180;
                    }
                } else if (strncmp(s, "ClearGab", 8) == 0) {
                    g->gab_timer = 0;
                    g->gab_text[0] = '\0';
                    g->gab_pending[0] = '\0';
                }
                break;
            }

            default:
                break;
        }
    }
}

/* ============================================================================
 * BattleManager & Game_Troop
 * ============================================================================ */

bool rpg_battle_enemy_alive(const RpgBattleEnemy *e) {
    return e && !e->hidden && e->hp > 0 && !e->states[1];
}

static bool actor_alive(const RpgGame *g, int actor_id) {
    if (actor_id <= 0 || actor_id >= RPG_MAX_ACTORS) return false;
    return g->actors[actor_id].hp > 0 && !g->actors[actor_id].states[1];
}

static int count_alive_enemies(const RpgGame *g) {
    int c = 0;
    for (int i = 0; i < g->battle.enemy_count; ++i) {
        if (rpg_battle_enemy_alive(&g->battle.enemies[i])) c++;
    }
    return c;
}

static int count_alive_party(const RpgGame *g) {
    int c = 0;
    for (int i = 0; i < g->party_count; ++i) {
        if (actor_alive(g, g->party[i])) c++;
    }
    return c;
}

static int first_alive_enemy(const RpgGame *g) {
    for (int i = 0; i < g->battle.enemy_count; ++i) {
        if (rpg_battle_enemy_alive(&g->battle.enemies[i])) return i;
    }
    return 0;
}

static int next_alive_actor_from(const RpgGame *g, int start) {
    for (int i = start; i < g->party_count; ++i) {
        if (actor_alive(g, g->party[i])) return i;
    }
    return -1;
}

static int eval_damage_formula(const RpgDamageData *dmg, int a_atk, int a_mat, int b_def, int b_mdf) {
    if (!dmg || dmg->type == 0) return 0;
    const char *f = dmg->formula;
    int val = 0;
    if (f && f[0]) {
        /* Handle standard RPG Maker MV formulas (a.atk*N - b.def*M, a.mat*N - b.mdf*M, or flat numbers) */
        if (strstr(f, "a.mat")) {
            val = a_mat * 3 - b_mdf;
        } else if (strstr(f, "a.atk")) {
            val = a_atk * 4 - b_def * 2;
        } else {
            val = atoi(f);
            if (val == 0) val = a_atk * 3 - b_def;
        }
    } else {
        val = a_atk * 4 - b_def * 2;
    }
    if (val < 1) val = 1;
    int var = dmg->variance > 0 ? dmg->variance : 20;
    int spread = (val * var) / 100;
    if (spread > 0) val += (rand() % (spread * 2 + 1)) - spread;
    if (val < 1) val = 1;
    return val;
}

static bool troop_page_meets_cond(const RpgGame *g, const RpgTroopPageData *pg, bool turn_ending) {
    if (!pg->turn_ending && !pg->turn_valid && !pg->enemy_valid && !pg->actor_valid && !pg->switch_valid) {
        return false;
    }
    if (pg->turn_ending && !turn_ending) return false;
    if (pg->turn_valid) {
        int n = g->battle.turn_count;
        if (pg->turn_b == 0) { if (n != pg->turn_a) return false; }
        else { if (n < pg->turn_a || ((n - pg->turn_a) % pg->turn_b) != 0) return false; }
    }
    if (pg->enemy_valid) {
        int ei = pg->enemy_index;
        if (ei < 0 || ei >= g->battle.enemy_count) return false;
        const RpgBattleEnemy *e = &g->battle.enemies[ei];
        int mhp = (e->enemy_id > 0 && e->enemy_id < g->db.enemy_count) ? g->db.enemies[e->enemy_id].params[0] : 100;
        int pct = mhp > 0 ? (e->hp * 100) / mhp : 0;
        if (pct > pg->enemy_hp) return false;
    }
    if (pg->actor_valid) {
        int aid = pg->actor_id;
        if (aid <= 0 || aid >= RPG_MAX_ACTORS) return false;
        int mhp = rpg_actor_param(g, aid, 0);
        int pct = mhp > 0 ? (g->actors[aid].hp * 100) / mhp : 0;
        if (pct > pg->actor_hp) return false;
    }
    if (pg->switch_valid && !rpg_game_get_switch(g, pg->switch_id)) return false;
    return true;
}

static bool check_troop_events(RpgGame *g, bool turn_ending) {
    if (!g->battle.troop || g->battle.interp.active) return false;
    const RpgTroopData *tr = g->battle.troop;
    for (int i = 0; i < tr->page_count && i < 64; ++i) {
        const RpgTroopPageData *pg = &tr->pages[i];
        if (!pg->cmds || pg->cmd_count <= 0) continue;
        if (pg->span != 2 && g->battle.page_ran[i]) continue;
        if (troop_page_meets_cond(g, pg, turn_ending)) {
            if (pg->span != 2) g->battle.page_ran[i] = true;
            rpg_interp_setup(&g->battle.interp, pg->cmds, pg->cmd_count, 0);
            return true;
        }
    }
    return false;
}

bool rpg_battle_start(RpgGame *g, int troop_id, bool can_escape, bool can_lose) {
    rpg_data_free_troop(g->battle.troop);
    memset(&g->battle, 0, sizeof(g->battle));

    RpgTroopData *tr = rpg_data_load_troop(troop_id);
    if (!tr) return false;

    g->battle.active = true;
    g->battle.troop = tr;
    g->battle.can_escape = can_escape;
    g->battle.can_lose = can_lose;
    g->battle.enemy_count = tr->member_count;

    for (int i = 0; i < tr->member_count; ++i) {
        RpgBattleEnemy *e = &g->battle.enemies[i];
        e->enemy_id = tr->members[i].enemy_id;
        e->x = tr->members[i].x;
        e->y = tr->members[i].y;
        e->hidden = tr->members[i].hidden;
        if (e->enemy_id > 0 && e->enemy_id < g->db.enemy_count) {
            e->hp = g->db.enemies[e->enemy_id].params[0];
            e->mp = g->db.enemies[e->enemy_id].params[1];
        } else {
            e->hp = 100;
            e->mp = 0;
        }
    }

    g->battle.turn_count = 0;
    g->battle.phase = RPG_BPHASE_START;
    g->battle.target_cursor = first_alive_enemy(g);
    snprintf(g->battle.log_line, sizeof(g->battle.log_line), "%s appeared!", tr->name);
    g->battle.log_timer = 45;
    g->scene = RPG_SCENE_BATTLE;
    return true;
}

void rpg_battle_end(RpgGame *g, int result) {
    g->battle.result = result;
    g->battle.active = false;
    rpg_data_free_troop(g->battle.troop);
    g->battle.troop = NULL;
    if (result == 2 && !g->battle.can_lose) {
        g->scene = RPG_SCENE_GAMEOVER;
    } else {
        g->scene = RPG_SCENE_MAP;
    }
}

static void build_turn_queue(RpgGame *g) {
    RpgBattleState *b = &g->battle;
    b->queue_count = 0;
    b->queue_idx = 0;
    memset(b->guarding, 0, sizeof(b->guarding));

    /* Actor actions */
    for (int i = 0; i < g->party_count; ++i) {
        int aid = g->party[i];
        if (!actor_alive(g, aid)) continue;
        RpgBattleAction act = b->actor_actions[i];
        act.is_enemy = false;
        act.index = i;
        act.speed = rpg_actor_param(g, aid, 6) + (rand() % 5);
        if (act.kind == 3) { b->guarding[i] = true; act.speed += 2000; }
        if (b->queue_count < 24) b->queue[b->queue_count++] = act;
    }

    /* Enemy actions */
    for (int i = 0; i < b->enemy_count; ++i) {
        const RpgBattleEnemy *e = &b->enemies[i];
        if (!rpg_battle_enemy_alive(e)) continue;
        if (e->enemy_id <= 0 || e->enemy_id >= g->db.enemy_count) continue;
        const RpgEnemyData *ed = &g->db.enemies[e->enemy_id];
        if (ed->action_count <= 0) continue;

        /* Weighted pick from actions[] */
        int total_r = 0;
        for (int a = 0; a < ed->action_count; ++a) total_r += (ed->actions[a].rating > 0 ? ed->actions[a].rating : 1);
        int pick = (total_r > 0) ? (rand() % total_r) : 0;
        int chosen_skill = ed->actions[0].skill_id;
        for (int a = 0; a < ed->action_count; ++a) {
            int r = ed->actions[a].rating > 0 ? ed->actions[a].rating : 1;
            if (pick < r) { chosen_skill = ed->actions[a].skill_id; break; }
            pick -= r;
        }

        /* Pick random living party member */
        int alive[8], ac = 0;
        for (int p = 0; p < g->party_count; ++p) if (actor_alive(g, g->party[p])) alive[ac++] = p;
        if (ac == 0) continue;

        RpgBattleAction act;
        memset(&act, 0, sizeof(act));
        act.is_enemy = true;
        act.index = i;
        act.kind = 1;
        act.skill_id = chosen_skill;
        act.target_idx = alive[rand() % ac];
        act.speed = ed->params[6] + (rand() % 5);
        if (b->queue_count < 24) b->queue[b->queue_count++] = act;
    }

    /* Sort descending by speed */
    for (int i = 0; i < b->queue_count; ++i) {
        for (int j = i + 1; j < b->queue_count; ++j) {
            if (b->queue[j].speed > b->queue[i].speed) {
                RpgBattleAction tmp = b->queue[i];
                b->queue[i] = b->queue[j];
                b->queue[j] = tmp;
            }
        }
    }
}

static void execute_battle_action(RpgGame *g, const RpgBattleAction *act) {
    RpgBattleState *b = &g->battle;
    if (!act->is_enemy) {
        int aid = g->party[act->index];
        if (!actor_alive(g, aid)) return;
        const char *aname = g->actors[aid].name;

        if (act->kind == 3) {
            snprintf(b->log_line, sizeof(b->log_line), "%s guards!", aname);
            b->log_timer = 32;
            return;
        }
        if (act->kind == 4) {
            if (b->can_escape && (rand() % 100) < 65) {
                snprintf(b->log_line, sizeof(b->log_line), "Escaped from battle!");
                rpg_battle_end(g, 1);
            } else {
                snprintf(b->log_line, sizeof(b->log_line), "Couldn't escape!");
                b->log_timer = 40;
            }
            return;
        }
        if (act->kind == 2) { /* Item */
            int tid = g->party[act->index];
            const char *iname = (act->item_id > 0 && act->item_id < g->db.item_count) ? g->db.items[act->item_id].name : "Item";
            rpg_game_use_item(g, act->item_id, tid);
            snprintf(b->log_line, sizeof(b->log_line), "%s uses %s!", aname, iname);
            b->log_timer = 40;
            return;
        }

        /* Attack (skill 1) or Skill */
        int skid = (act->kind == 0) ? 1 : act->skill_id;
        const RpgSkillData *sk = (skid > 0 && skid < g->db.skill_count) ? &g->db.skills[skid] : NULL;
        if (sk && sk->mp_cost > 0) {
            if (g->actors[aid].mp < sk->mp_cost) {
                snprintf(b->log_line, sizeof(b->log_line), "%s lacks %s!", aname, g->db.sys.mp_name);
                b->log_timer = 32;
                return;
            }
            g->actors[aid].mp -= sk->mp_cost;
        }

        /* Ally-targeted skill */
        if (sk && (sk->scope == 7 || sk->scope == 8 || sk->scope == 11)) {
            bool dummy = false;
            apply_effects_to_actor(g, sk->effects, sk->effect_count, aid, &dummy);
            snprintf(b->log_line, sizeof(b->log_line), "%s casts %s!", aname, sk->name);
            b->log_timer = 40;
            return;
        }

        int tidx = act->target_idx;
        if (tidx < 0 || tidx >= b->enemy_count || !rpg_battle_enemy_alive(&b->enemies[tidx])) {
            tidx = first_alive_enemy(g);
        }
        RpgBattleEnemy *en = &b->enemies[tidx];
        if (!rpg_battle_enemy_alive(en)) return;
        const RpgEnemyData *ed = (en->enemy_id > 0 && en->enemy_id < g->db.enemy_count) ? &g->db.enemies[en->enemy_id] : NULL;
        int dmg = eval_damage_formula(sk ? &sk->damage : NULL,
                                      rpg_actor_param(g, aid, 2), rpg_actor_param(g, aid, 4),
                                      ed ? ed->params[3] : 10, ed ? ed->params[5] : 10);
        if (sk && sk->damage.type == 0) dmg = 0;
        en->hp -= dmg;
        en->flash_timer = 14;
        if (en->hp <= 0) {
            en->hp = 0;
            en->states[1] = 1;
            snprintf(b->log_line, sizeof(b->log_line), "%s destroys %s! (%d dmg)", aname, ed ? ed->name : "Enemy", dmg);
        } else {
            snprintf(b->log_line, sizeof(b->log_line), "%s hits %s for %d!", aname, ed ? ed->name : "Enemy", dmg);
        }
        b->log_timer = 42;
    } else {
        /* Enemy turn */
        RpgBattleEnemy *en = &b->enemies[act->index];
        if (!rpg_battle_enemy_alive(en)) return;
        const RpgEnemyData *ed = (en->enemy_id > 0 && en->enemy_id < g->db.enemy_count) ? &g->db.enemies[en->enemy_id] : NULL;
        const RpgSkillData *sk = (act->skill_id > 0 && act->skill_id < g->db.skill_count) ? &g->db.skills[act->skill_id] : NULL;

        int pidx = act->target_idx;
        if (pidx < 0 || pidx >= g->party_count || !actor_alive(g, g->party[pidx])) {
            pidx = next_alive_actor_from(g, 0);
            if (pidx < 0) return;
        }
        int aid = g->party[pidx];
        int dmg = 0;
        if (sk && sk->damage.type > 0) {
            dmg = eval_damage_formula(&sk->damage,
                                      ed ? ed->params[2] : 12, ed ? ed->params[4] : 12,
                                      rpg_actor_param(g, aid, 3), rpg_actor_param(g, aid, 5));
            if (b->guarding[pidx]) dmg = (dmg + 1) / 2;
            rpg_actor_change_hp(g, aid, -dmg, true);
        }
        if (sk && sk->effect_count > 0) {
            bool dummy = false;
            apply_effects_to_actor(g, sk->effects, sk->effect_count, aid, &dummy);
        }
        snprintf(b->log_line, sizeof(b->log_line), "%s uses %s on %s! (%d)",
                 ed ? ed->name : "Enemy", sk ? sk->name : "Attack", g->actors[aid].name, dmg);
        b->log_timer = 44;
    }
}

void rpg_battle_update(RpgGame *g, const RpgInput *in) {
    RpgBattleState *b = &g->battle;
    if (!b->active) return;

    for (int i = 0; i < b->enemy_count; ++i) {
        if (b->enemies[i].flash_timer > 0) b->enemies[i].flash_timer--;
    }

    /* Battle messages & troop interpreter take priority */
    if (g->msg.active) return;
    if (b->interp.active) {
        rpg_interp_update(g, &b->interp, in);
        return;
    }

    if (b->log_timer > 0) {
        b->log_timer--;
        if (rpg_input_triggered(in, RPG_BTN_OK)) b->log_timer = 0;
        return;
    }

    /* Victory / Defeat checks */
    if (b->phase != RPG_BPHASE_END) {
        if (count_alive_enemies(g) == 0) {
            int gold_gain = 0;
            for (int i = 0; i < b->enemy_count; ++i) {
                int eid = b->enemies[i].enemy_id;
                if (eid > 0 && eid < g->db.enemy_count) gold_gain += g->db.enemies[eid].gold;
            }
            g->gold += gold_gain;
            snprintf(b->log_line, sizeof(b->log_line), "Victory!%s", gold_gain > 0 ? " Found silver coins." : "");
            b->result = 0;
            b->phase = RPG_BPHASE_END;
            b->log_timer = 55;
            return;
        }
        if (count_alive_party(g) == 0) {
            snprintf(b->log_line, sizeof(b->log_line), "Your party has fallen...");
            b->result = 2;
            b->phase = RPG_BPHASE_END;
            b->log_timer = 65;
            return;
        }
    }

    switch (b->phase) {
        case RPG_BPHASE_START:
            if (check_troop_events(g, false)) return;
            b->input_actor_idx = next_alive_actor_from(g, 0);
            b->cmd_cursor = 0;
            b->phase = RPG_BPHASE_ACTOR_CMD;
            break;

        case RPG_BPHASE_ACTOR_CMD: {
            if (b->input_actor_idx < 0) {
                build_turn_queue(g);
                b->turn_count++;
                for (int i = 0; i < 64; ++i) {
                    if (b->troop && i < b->troop->page_count && b->troop->pages[i].span == 1) b->page_ran[i] = false;
                }
                b->phase = RPG_BPHASE_TURN_EXEC;
                break;
            }
            if (rpg_input_repeated(in, RPG_BTN_UP)) b->cmd_cursor = (b->cmd_cursor + 4) % 5;
            else if (rpg_input_repeated(in, RPG_BTN_DOWN)) b->cmd_cursor = (b->cmd_cursor + 1) % 5;
            else if (rpg_input_triggered(in, RPG_BTN_OK)) {
                if (b->cmd_cursor == 0) { /* Attack -> select limb/enemy */
                    b->actor_actions[b->input_actor_idx].kind = 0;
                    b->actor_actions[b->input_actor_idx].skill_id = 1;
                    b->target_cursor = first_alive_enemy(g);
                    b->phase = RPG_BPHASE_TARGET_ENEMY;
                } else if (b->cmd_cursor == 1) { /* Skill */
                    b->list_cursor = 0; b->list_scroll = 0;
                    b->phase = RPG_BPHASE_SKILL;
                } else if (b->cmd_cursor == 2) { /* Guard */
                    b->actor_actions[b->input_actor_idx].kind = 3;
                    b->input_actor_idx = next_alive_actor_from(g, b->input_actor_idx + 1);
                    b->cmd_cursor = 0;
                } else if (b->cmd_cursor == 3) { /* Item */
                    b->list_cursor = 0; b->list_scroll = 0;
                    b->phase = RPG_BPHASE_ITEM;
                } else if (b->cmd_cursor == 4) { /* Run */
                    b->actor_actions[b->input_actor_idx].kind = 4;
                    b->input_actor_idx = -1;
                }
            }
            break;
        }

        case RPG_BPHASE_TARGET_ENEMY: {
            int alive[12], ac = 0, cur_pos = 0;
            for (int i = 0; i < b->enemy_count; ++i) {
                if (rpg_battle_enemy_alive(&b->enemies[i])) {
                    if (i == b->target_cursor) cur_pos = ac;
                    alive[ac++] = i;
                }
            }
            if (ac == 0) { b->phase = RPG_BPHASE_ACTOR_CMD; break; }
            if (rpg_input_repeated(in, RPG_BTN_UP) || rpg_input_repeated(in, RPG_BTN_LEFT)) {
                cur_pos = (cur_pos + ac - 1) % ac;
                b->target_cursor = alive[cur_pos];
            } else if (rpg_input_repeated(in, RPG_BTN_DOWN) || rpg_input_repeated(in, RPG_BTN_RIGHT)) {
                cur_pos = (cur_pos + 1) % ac;
                b->target_cursor = alive[cur_pos];
            } else if (rpg_input_triggered(in, RPG_BTN_CANCEL)) {
                b->phase = RPG_BPHASE_ACTOR_CMD;
            } else if (rpg_input_triggered(in, RPG_BTN_OK)) {
                b->actor_actions[b->input_actor_idx].target_idx = b->target_cursor;
                b->input_actor_idx = next_alive_actor_from(g, b->input_actor_idx + 1);
                b->cmd_cursor = 0;
                b->phase = RPG_BPHASE_ACTOR_CMD;
            }
            break;
        }

        case RPG_BPHASE_SKILL: {
            int aid = g->party[b->input_actor_idx];
            int count = (aid > 0 && aid < RPG_MAX_ACTORS) ? g->actors[aid].skill_count : 0;
            if (rpg_input_triggered(in, RPG_BTN_CANCEL)) { b->phase = RPG_BPHASE_ACTOR_CMD; break; }
            if (count == 0) break;
            if (rpg_input_repeated(in, RPG_BTN_UP)) b->list_cursor = (b->list_cursor + count - 1) % count;
            else if (rpg_input_repeated(in, RPG_BTN_DOWN)) b->list_cursor = (b->list_cursor + 1) % count;
            else if (rpg_input_triggered(in, RPG_BTN_OK)) {
                int skid = g->actors[aid].skills[b->list_cursor];
                b->actor_actions[b->input_actor_idx].kind = 1;
                b->actor_actions[b->input_actor_idx].skill_id = skid;
                b->target_cursor = first_alive_enemy(g);
                b->phase = RPG_BPHASE_TARGET_ENEMY;
            }
            break;
        }

        case RPG_BPHASE_ITEM: {
            int ids[RPG_MAX_ITEMS], count = 0;
            for (int i = 1; i < g->db.item_count && i < RPG_MAX_ITEMS; ++i) {
                if (g->items[i] > 0 && g->db.items[i].name[0]) ids[count++] = i;
            }
            if (rpg_input_triggered(in, RPG_BTN_CANCEL)) { b->phase = RPG_BPHASE_ACTOR_CMD; break; }
            if (count == 0) break;
            if (rpg_input_repeated(in, RPG_BTN_UP)) b->list_cursor = (b->list_cursor + count - 1) % count;
            else if (rpg_input_repeated(in, RPG_BTN_DOWN)) b->list_cursor = (b->list_cursor + 1) % count;
            else if (rpg_input_triggered(in, RPG_BTN_OK)) {
                b->actor_actions[b->input_actor_idx].kind = 2;
                b->actor_actions[b->input_actor_idx].item_id = ids[b->list_cursor];
                b->input_actor_idx = next_alive_actor_from(g, b->input_actor_idx + 1);
                b->cmd_cursor = 0;
                b->phase = RPG_BPHASE_ACTOR_CMD;
            }
            break;
        }

        case RPG_BPHASE_TURN_EXEC:
            if (check_troop_events(g, false)) return;
            if (b->queue_idx < b->queue_count) {
                execute_battle_action(g, &b->queue[b->queue_idx++]);
            } else {
                b->phase = RPG_BPHASE_TURN_END;
            }
            break;

        case RPG_BPHASE_TURN_END:
            if (check_troop_events(g, true)) return;
            b->input_actor_idx = next_alive_actor_from(g, 0);
            b->cmd_cursor = 0;
            b->phase = RPG_BPHASE_ACTOR_CMD;
            break;

        case RPG_BPHASE_END:
            rpg_battle_end(g, b->result);
            break;
    }
}
