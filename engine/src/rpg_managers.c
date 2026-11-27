#include "rpg_managers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_str(char *dst, size_t dst_sz, yyjson_val *v) {
    if (v && yyjson_is_str(v)) snprintf(dst, dst_sz, "%s", yyjson_get_str(v));
    else if (dst_sz > 0) dst[0] = '\0';
}

static int get_int(yyjson_val *obj, const char *key, int def) {
    yyjson_val *v = yyjson_obj_get(obj, key);
    if (!v) return def;
    if (yyjson_is_int(v)) return (int)yyjson_get_sint(v);
    if (yyjson_is_num(v)) return (int)yyjson_get_num(v);
    return def;
}

static bool get_bool(yyjson_val *obj, const char *key, bool def) {
    yyjson_val *v = yyjson_obj_get(obj, key);
    return (v && yyjson_is_bool(v)) ? yyjson_get_bool(v) : def;
}

static yyjson_doc *load_json_asset(const char *rel_path) {
    size_t sz = 0;
    uint8_t *raw = rpg_read_asset(rel_path, &sz);
    if (!raw) { rpg_log_error("Missing JSON asset: %s", rel_path); return NULL; }
    yyjson_doc *doc = yyjson_read((const char *)raw, sz, 0);
    free(raw);
    if (!doc) rpg_log_error("Failed to parse JSON: %s", rel_path);
    return doc;
}

static RpgCmd *parse_cmd_list(yyjson_val *arr, int *out_count) {
    *out_count = 0;
    if (!arr || !yyjson_is_arr(arr)) return NULL;
    size_t n = yyjson_arr_size(arr);
    if (n == 0) return NULL;
    RpgCmd *cmds = (RpgCmd *)calloc(n, sizeof(RpgCmd));
    if (!cmds) return NULL;
    size_t idx = 0, max = 0;
    yyjson_val *item = NULL;
    yyjson_arr_foreach(arr, idx, max, item) {
        cmds[idx].code = get_int(item, "code", 0);
        cmds[idx].indent = get_int(item, "indent", 0);
        cmds[idx].params = yyjson_obj_get(item, "parameters");
    }
    *out_count = (int)n;
    return cmds;
}

bool rpg_data_load_database(RpgDatabase *db) {
    memset(db, 0, sizeof(*db));
    double t0 = rpg_now_ms();

    yyjson_doc *sdoc = load_json_asset("data/System.json");
    if (!sdoc) return false;
    yyjson_val *sr = yyjson_doc_get_root(sdoc);
    copy_str(db->sys.game_title, sizeof(db->sys.game_title), yyjson_obj_get(sr, "gameTitle"));
    copy_str(db->sys.title1_name, sizeof(db->sys.title1_name), yyjson_obj_get(sr, "title1Name"));
    copy_str(db->sys.title2_name, sizeof(db->sys.title2_name), yyjson_obj_get(sr, "title2Name"));
    snprintf(db->sys.hp_name, sizeof(db->sys.hp_name), "HP");
    snprintf(db->sys.mp_name, sizeof(db->sys.mp_name), "MP");
    yyjson_val *terms = yyjson_obj_get(sr, "terms");
    if (terms) {
        yyjson_val *basic = yyjson_obj_get(terms, "basic");
        if (basic && yyjson_is_arr(basic)) {
            if (yyjson_arr_get(basic, 3)) copy_str(db->sys.hp_name, sizeof(db->sys.hp_name), yyjson_arr_get(basic, 3));
            if (yyjson_arr_get(basic, 5)) copy_str(db->sys.mp_name, sizeof(db->sys.mp_name), yyjson_arr_get(basic, 5));
        }
    }
    yyjson_val *et = yyjson_obj_get(sr, "equipTypes");
    if (et && yyjson_is_arr(et)) {
        size_t i, m; yyjson_val *v;
        yyjson_arr_foreach(et, i, m, v) {
            if (i < 6) copy_str(db->sys.equip_types[i], sizeof(db->sys.equip_types[i]), v);
        }
    }
    db->sys.start_map_id = get_int(sr, "startMapId", 1);
    db->sys.start_x = get_int(sr, "startX", 0);
    db->sys.start_y = get_int(sr, "startY", 0);
    db->sys.opt_transparent = get_bool(sr, "optTransparent", false);
    yyjson_val *sw_arr = yyjson_obj_get(sr, "switches");
    yyjson_val *var_arr = yyjson_obj_get(sr, "variables");
    db->sys.num_switches = sw_arr ? (int)yyjson_arr_size(sw_arr) : 5000;
    db->sys.num_variables = var_arr ? (int)yyjson_arr_size(var_arr) : 5000;
    yyjson_val *pm = yyjson_obj_get(sr, "partyMembers");
    if (pm && yyjson_is_arr(pm)) {
        size_t i, m; yyjson_val *v;
        yyjson_arr_foreach(pm, i, m, v) {
            if (i < 8) db->sys.party_members[db->sys.party_count++] = (int)yyjson_get_sint(v);
        }
    }
    yyjson_doc_free(sdoc);

    yyjson_doc *tdoc = load_json_asset("data/Tilesets.json");
    if (!tdoc) return false;
    yyjson_val *tr = yyjson_doc_get_root(tdoc);
    if (yyjson_is_arr(tr)) {
        size_t n = yyjson_arr_size(tr);
        db->tilesets = (RpgTilesetData *)calloc(n, sizeof(RpgTilesetData));
        db->tileset_count = (int)n;
        size_t i, m; yyjson_val *ts;
        yyjson_arr_foreach(tr, i, m, ts) {
            if (!ts || yyjson_is_null(ts)) continue;
            RpgTilesetData *dst = &db->tilesets[i];
            dst->id = get_int(ts, "id", (int)i);
            dst->mode = get_int(ts, "mode", 1);
            yyjson_val *names = yyjson_obj_get(ts, "tilesetNames");
            if (names && yyjson_is_arr(names)) {
                size_t j, jm; yyjson_val *nv;
                yyjson_arr_foreach(names, j, jm, nv) {
                    if (j < 9) copy_str(dst->names[j], sizeof(dst->names[j]), nv);
                }
            }
            yyjson_val *flags = yyjson_obj_get(ts, "flags");
            if (flags && yyjson_is_arr(flags)) {
                size_t fn = yyjson_arr_size(flags);
                dst->flags = (uint16_t *)calloc(fn, sizeof(uint16_t));
                dst->flags_count = (int)fn;
                size_t j, jm; yyjson_val *fv;
                yyjson_arr_foreach(flags, j, jm, fv) dst->flags[j] = (uint16_t)yyjson_get_uint(fv);
            }
        }
    }
    yyjson_doc_free(tdoc);

    yyjson_doc *adoc = load_json_asset("data/Actors.json");
    if (adoc) {
        yyjson_val *ar = yyjson_doc_get_root(adoc);
        if (yyjson_is_arr(ar)) {
            size_t n = yyjson_arr_size(ar);
            db->actors = (RpgActorData *)calloc(n, sizeof(RpgActorData));
            db->actor_count = (int)n;
            size_t i, m; yyjson_val *ac;
            yyjson_arr_foreach(ar, i, m, ac) {
                if (!ac || yyjson_is_null(ac)) continue;
                db->actors[i].id = get_int(ac, "id", (int)i);
                copy_str(db->actors[i].name, sizeof(db->actors[i].name), yyjson_obj_get(ac, "name"));
                copy_str(db->actors[i].char_name, sizeof(db->actors[i].char_name), yyjson_obj_get(ac, "characterName"));
                db->actors[i].char_index = get_int(ac, "characterIndex", 0);
                copy_str(db->actors[i].face_name, sizeof(db->actors[i].face_name), yyjson_obj_get(ac, "faceName"));
                db->actors[i].face_index = get_int(ac, "faceIndex", 0);
                db->actors[i].class_id = get_int(ac, "classId", 1);
                db->actors[i].initial_level = get_int(ac, "initialLevel", 1);
                yyjson_val *eq = yyjson_obj_get(ac, "equips");
                if (eq && yyjson_is_arr(eq)) {
                    size_t ei, em; yyjson_val *ev;
                    yyjson_arr_foreach(eq, ei, em, ev) {
                        if (ei < 5) db->actors[i].equips[ei] = (int)yyjson_get_sint(ev);
                    }
                }
            }
        }
        yyjson_doc_free(adoc);
    }

    /* Items */
    yyjson_doc *idoc = load_json_asset("data/Items.json");
    if (idoc) {
        yyjson_val *ir = yyjson_doc_get_root(idoc);
        if (yyjson_is_arr(ir)) {
            size_t n = yyjson_arr_size(ir);
            db->items = (RpgItemData *)calloc(n, sizeof(RpgItemData));
            db->item_count = (int)n;
            size_t i, m; yyjson_val *it;
            yyjson_arr_foreach(ir, i, m, it) {
                if (!it || yyjson_is_null(it)) continue;
                RpgItemData *dst = &db->items[i];
                dst->id = get_int(it, "id", (int)i);
                copy_str(dst->name, sizeof(dst->name), yyjson_obj_get(it, "name"));
                copy_str(dst->description, sizeof(dst->description), yyjson_obj_get(it, "description"));
                dst->icon_index = get_int(it, "iconIndex", 0);
                dst->itype_id = get_int(it, "itypeId", 1);
                dst->consumable = get_bool(it, "consumable", true);
                dst->occasion = get_int(it, "occasion", 0);
                dst->scope = get_int(it, "scope", 0);
                dst->price = get_int(it, "price", 0);
                yyjson_val *dmg = yyjson_obj_get(it, "damage");
                if (dmg) {
                    dst->damage.type = get_int(dmg, "type", 0);
                    dst->damage.variance = get_int(dmg, "variance", 20);
                    dst->damage.critical = get_bool(dmg, "critical", false);
                    copy_str(dst->damage.formula, sizeof(dst->damage.formula), yyjson_obj_get(dmg, "formula"));
                }
                yyjson_val *effs = yyjson_obj_get(it, "effects");
                if (effs && yyjson_is_arr(effs)) {
                    size_t ei, em; yyjson_val *ef;
                    yyjson_arr_foreach(effs, ei, em, ef) {
                        if (dst->effect_count < 6) {
                            RpgEffect *e = &dst->effects[dst->effect_count++];
                            e->code = get_int(ef, "code", 0);
                            e->data_id = get_int(ef, "dataId", 0);
                            yyjson_val *v1 = yyjson_obj_get(ef, "value1");
                            yyjson_val *v2 = yyjson_obj_get(ef, "value2");
                            e->value1 = v1 ? (float)yyjson_get_num(v1) : 0.0f;
                            e->value2 = v2 ? (float)yyjson_get_num(v2) : 0.0f;
                        }
                    }
                }
            }
        }
        yyjson_doc_free(idoc);
    }

    /* Weapons & Armors */
    for (int kind = 0; kind < 2; ++kind) {
        yyjson_doc *edoc = load_json_asset(kind == 0 ? "data/Weapons.json" : "data/Armors.json");
        if (!edoc) continue;
        yyjson_val *er = yyjson_doc_get_root(edoc);
        if (yyjson_is_arr(er)) {
            size_t n = yyjson_arr_size(er);
            RpgEquipData *arr = (RpgEquipData *)calloc(n, sizeof(RpgEquipData));
            if (kind == 0) { db->weapons = arr; db->weapon_count = (int)n; }
            else           { db->armors  = arr; db->armor_count  = (int)n; }
            size_t i, m; yyjson_val *eq;
            yyjson_arr_foreach(er, i, m, eq) {
                if (!eq || yyjson_is_null(eq)) continue;
                RpgEquipData *dst = &arr[i];
                dst->id = get_int(eq, "id", (int)i);
                copy_str(dst->name, sizeof(dst->name), yyjson_obj_get(eq, "name"));
                copy_str(dst->description, sizeof(dst->description), yyjson_obj_get(eq, "description"));
                dst->icon_index = get_int(eq, "iconIndex", 0);
                dst->etype_id = get_int(eq, "etypeId", kind == 0 ? 1 : 4);
                dst->price = get_int(eq, "price", 0);
                yyjson_val *ps = yyjson_obj_get(eq, "params");
                if (ps && yyjson_is_arr(ps)) {
                    size_t pi, pm; yyjson_val *pv;
                    yyjson_arr_foreach(ps, pi, pm, pv) {
                        if (pi < 8) dst->params[pi] = (int)yyjson_get_sint(pv);
                    }
                }
            }
        }
        yyjson_doc_free(edoc);
    }

    /* Skills */
    yyjson_doc *skdoc = load_json_asset("data/Skills.json");
    if (skdoc) {
        yyjson_val *skr = yyjson_doc_get_root(skdoc);
        if (yyjson_is_arr(skr)) {
            size_t n = yyjson_arr_size(skr);
            db->skills = (RpgSkillData *)calloc(n, sizeof(RpgSkillData));
            db->skill_count = (int)n;
            size_t i, m; yyjson_val *sk;
            yyjson_arr_foreach(skr, i, m, sk) {
                if (!sk || yyjson_is_null(sk)) continue;
                RpgSkillData *dst = &db->skills[i];
                dst->id = get_int(sk, "id", (int)i);
                copy_str(dst->name, sizeof(dst->name), yyjson_obj_get(sk, "name"));
                copy_str(dst->description, sizeof(dst->description), yyjson_obj_get(sk, "description"));
                dst->icon_index = get_int(sk, "iconIndex", 0);
                dst->stype_id = get_int(sk, "stypeId", 1);
                dst->mp_cost = get_int(sk, "mpCost", 0);
                dst->tp_cost = get_int(sk, "tpCost", 0);
                dst->occasion = get_int(sk, "occasion", 0);
                dst->scope = get_int(sk, "scope", 0);
                yyjson_val *dmg = yyjson_obj_get(sk, "damage");
                if (dmg) {
                    dst->damage.type = get_int(dmg, "type", 0);
                    dst->damage.variance = get_int(dmg, "variance", 20);
                    dst->damage.critical = get_bool(dmg, "critical", false);
                    copy_str(dst->damage.formula, sizeof(dst->damage.formula), yyjson_obj_get(dmg, "formula"));
                }
                yyjson_val *effs = yyjson_obj_get(sk, "effects");
                if (effs && yyjson_is_arr(effs)) {
                    size_t ei, em; yyjson_val *ef;
                    yyjson_arr_foreach(effs, ei, em, ef) {
                        if (dst->effect_count < 6) {
                            RpgEffect *e = &dst->effects[dst->effect_count++];
                            e->code = get_int(ef, "code", 0);
                            e->data_id = get_int(ef, "dataId", 0);
                            yyjson_val *v1 = yyjson_obj_get(ef, "value1");
                            yyjson_val *v2 = yyjson_obj_get(ef, "value2");
                            e->value1 = v1 ? (float)yyjson_get_num(v1) : 0.0f;
                            e->value2 = v2 ? (float)yyjson_get_num(v2) : 0.0f;
                        }
                    }
                }
            }
        }
        yyjson_doc_free(skdoc);
    }

    /* States */
    yyjson_doc *stdoc = load_json_asset("data/States.json");
    if (stdoc) {
        yyjson_val *str = yyjson_doc_get_root(stdoc);
        if (yyjson_is_arr(str)) {
            size_t n = yyjson_arr_size(str);
            db->states = (RpgStateData *)calloc(n, sizeof(RpgStateData));
            db->state_count = (int)n;
            size_t i, m; yyjson_val *st;
            yyjson_arr_foreach(str, i, m, st) {
                if (!st || yyjson_is_null(st)) continue;
                db->states[i].id = get_int(st, "id", (int)i);
                copy_str(db->states[i].name, sizeof(db->states[i].name), yyjson_obj_get(st, "name"));
                db->states[i].icon_index = get_int(st, "iconIndex", 0);
                db->states[i].restriction = get_int(st, "restriction", 0);
                db->states[i].priority = get_int(st, "priority", 50);
            }
        }
        yyjson_doc_free(stdoc);
    }

    /* Classes */
    yyjson_doc *cldoc = load_json_asset("data/Classes.json");
    if (cldoc) {
        yyjson_val *clr = yyjson_doc_get_root(cldoc);
        if (yyjson_is_arr(clr)) {
            size_t n = yyjson_arr_size(clr);
            db->classes = (RpgClassData *)calloc(n, sizeof(RpgClassData));
            db->class_count = (int)n;
            size_t i, m; yyjson_val *cl;
            yyjson_arr_foreach(clr, i, m, cl) {
                if (!cl || yyjson_is_null(cl)) continue;
                db->classes[i].id = get_int(cl, "id", (int)i);
                copy_str(db->classes[i].name, sizeof(db->classes[i].name), yyjson_obj_get(cl, "name"));
                yyjson_val *ep = yyjson_obj_get(cl, "expParams");
                if (ep && yyjson_is_arr(ep)) {
                    size_t ei, em; yyjson_val *ev;
                    yyjson_arr_foreach(ep, ei, em, ev) {
                        if (ei < 4) db->classes[i].exp_params[ei] = (int)yyjson_get_sint(ev);
                    }
                }
                yyjson_val *ps = yyjson_obj_get(cl, "params");
                if (ps && yyjson_is_arr(ps)) {
                    size_t pi, pm; yyjson_val *row;
                    yyjson_arr_foreach(ps, pi, pm, row) {
                        if (pi < 8 && yyjson_is_arr(row)) {
                            size_t li, lm; yyjson_val *lv;
                            yyjson_arr_foreach(row, li, lm, lv) {
                                if (li < 100) db->classes[i].params[pi][li] = (int)yyjson_get_sint(lv);
                            }
                        }
                    }
                }
            }
        }
        yyjson_doc_free(cldoc);
    }

    /* Enemies */
    yyjson_doc *endoc = load_json_asset("data/Enemies.json");
    if (endoc) {
        yyjson_val *enr = yyjson_doc_get_root(endoc);
        if (yyjson_is_arr(enr)) {
            size_t n = yyjson_arr_size(enr);
            db->enemies = (RpgEnemyData *)calloc(n, sizeof(RpgEnemyData));
            db->enemy_count = (int)n;
            size_t i, m; yyjson_val *en;
            yyjson_arr_foreach(enr, i, m, en) {
                if (!en || yyjson_is_null(en)) continue;
                RpgEnemyData *dst = &db->enemies[i];
                dst->id = get_int(en, "id", (int)i);
                copy_str(dst->name, sizeof(dst->name), yyjson_obj_get(en, "name"));
                copy_str(dst->battler_name, sizeof(dst->battler_name), yyjson_obj_get(en, "battlerName"));
                dst->exp = get_int(en, "exp", 0);
                dst->gold = get_int(en, "gold", 0);
                yyjson_val *ps = yyjson_obj_get(en, "params");
                if (ps && yyjson_is_arr(ps)) {
                    size_t pi, pm; yyjson_val *pv;
                    yyjson_arr_foreach(ps, pi, pm, pv) {
                        if (pi < 8) dst->params[pi] = (int)yyjson_get_sint(pv);
                    }
                }
                yyjson_val *acts = yyjson_obj_get(en, "actions");
                if (acts && yyjson_is_arr(acts)) {
                    size_t ai, am; yyjson_val *ac;
                    yyjson_arr_foreach(acts, ai, am, ac) {
                        if (dst->action_count < 16) {
                            RpgEnemyAction *ea = &dst->actions[dst->action_count++];
                            ea->skill_id = get_int(ac, "skillId", 1);
                            ea->rating = get_int(ac, "rating", 5);
                            ea->cond_type = get_int(ac, "conditionType", 0);
                            yyjson_val *p1 = yyjson_obj_get(ac, "conditionParam1");
                            yyjson_val *p2 = yyjson_obj_get(ac, "conditionParam2");
                            ea->cond_p1 = p1 ? (float)yyjson_get_num(p1) : 0.0f;
                            ea->cond_p2 = p2 ? (float)yyjson_get_num(p2) : 0.0f;
                        }
                    }
                }
            }
        }
        yyjson_doc_free(endoc);
    }

    yyjson_doc *cedoc = load_json_asset("data/CommonEvents_meta.json");
    if (cedoc) {
        yyjson_val *cr = yyjson_doc_get_root(cedoc);
        if (yyjson_is_arr(cr)) {
            size_t n = yyjson_arr_size(cr);
            db->common_events = (RpgCommonEventData *)calloc(n, sizeof(RpgCommonEventData));
            db->common_event_count = (int)n;
            size_t i, m; yyjson_val *ce;
            yyjson_arr_foreach(cr, i, m, ce) {
                if (!ce || yyjson_is_null(ce)) continue;
                db->common_events[i].id = get_int(ce, "id", (int)i);
                db->common_events[i].trigger = get_int(ce, "trigger", 0);
                db->common_events[i].switch_id = get_int(ce, "switchId", 1);
                copy_str(db->common_events[i].name, sizeof(db->common_events[i].name), yyjson_obj_get(ce, "name"));
            }
        }
        yyjson_doc_free(cedoc);
    }

    rpg_log_info("DataManager loaded in %.1f ms (tilesets=%d, actors=%d, items=%d, skills=%d, ce=%d)",
                 rpg_now_ms() - t0, db->tileset_count, db->actor_count, db->item_count, db->skill_count, db->common_event_count);
    return true;
}

void rpg_data_free_database(RpgDatabase *db) {
    if (db->tilesets) {
        for (int i = 0; i < db->tileset_count; ++i) free(db->tilesets[i].flags);
        free(db->tilesets);
    }
    free(db->actors);
    free(db->items);
    free(db->weapons);
    free(db->armors);
    free(db->skills);
    free(db->states);
    free(db->classes);
    free(db->enemies);
    if (db->common_events) {
        for (int i = 0; i < db->common_event_count; ++i) {
            free(db->common_events[i].cmds);
            if (db->common_events[i].doc) yyjson_doc_free(db->common_events[i].doc);
        }
        free(db->common_events);
    }
    memset(db, 0, sizeof(*db));
}

const RpgCommonEventData *rpg_data_get_common_event(RpgDatabase *db, int id) {
    if (id <= 0 || id >= db->common_event_count) return NULL;
    RpgCommonEventData *ce = &db->common_events[id];
    if (ce->id <= 0) return NULL;
    if (!ce->loaded) {
        char path[96];
        snprintf(path, sizeof(path), "data/common_events/%d.json", id);
        ce->doc = load_json_asset(path);
        if (ce->doc) ce->cmds = parse_cmd_list(yyjson_doc_get_root(ce->doc), &ce->cmd_count);
        ce->loaded = true;
    }
    return ce;
}

RpgMapData *rpg_data_load_map(int map_id) {
    double t0 = rpg_now_ms();
    char path[64];
    snprintf(path, sizeof(path), "data/Map%03d.json", map_id);
    yyjson_doc *doc = load_json_asset(path);
    if (!doc) return NULL;

    yyjson_val *r = yyjson_doc_get_root(doc);
    RpgMapData *map = (RpgMapData *)calloc(1, sizeof(RpgMapData));
    if (!map) { yyjson_doc_free(doc); return NULL; }

    map->id = map_id;
    map->doc = doc;
    map->width = get_int(r, "width", 17);
    map->height = get_int(r, "height", 13);
    map->tileset_id = get_int(r, "tilesetId", 1);
    map->scroll_type = get_int(r, "scrollType", 0);
    copy_str(map->parallax_name, sizeof(map->parallax_name), yyjson_obj_get(r, "parallaxName"));
    map->parallax_loop_x = get_bool(r, "parallaxLoopX", false);
    map->parallax_loop_y = get_bool(r, "parallaxLoopY", false);
    map->parallax_sx = get_int(r, "parallaxSx", 0);
    map->parallax_sy = get_int(r, "parallaxSy", 0);
    map->parallax_show = get_bool(r, "parallaxShow", false);
    copy_str(map->battleback1_name, sizeof(map->battleback1_name), yyjson_obj_get(r, "battleback1Name"));
    copy_str(map->battleback2_name, sizeof(map->battleback2_name), yyjson_obj_get(r, "battleback2Name"));

    size_t total_tiles = (size_t)map->width * (size_t)map->height * 6;
    map->tiles = (uint16_t *)calloc(total_tiles, sizeof(uint16_t));
    yyjson_val *darr = yyjson_obj_get(r, "data");
    if (darr && yyjson_is_arr(darr)) {
        size_t i, m; yyjson_val *tv;
        yyjson_arr_foreach(darr, i, m, tv) {
            if (i < total_tiles) map->tiles[i] = (uint16_t)yyjson_get_uint(tv);
        }
    }

    yyjson_val *earr = yyjson_obj_get(r, "events");
    if (earr && yyjson_is_arr(earr)) {
        size_t n = yyjson_arr_size(earr);
        map->max_event_id = (int)n - 1;
        map->events = (RpgMapEventData **)calloc(n, sizeof(RpgMapEventData *));
        size_t i, m; yyjson_val *ev;
        yyjson_arr_foreach(earr, i, m, ev) {
            if (!ev || yyjson_is_null(ev)) continue;
            RpgMapEventData *ed = (RpgMapEventData *)calloc(1, sizeof(RpgMapEventData));
            ed->id = get_int(ev, "id", (int)i);
            ed->x = get_int(ev, "x", 0);
            ed->y = get_int(ev, "y", 0);
            copy_str(ed->name, sizeof(ed->name), yyjson_obj_get(ev, "name"));

            yyjson_val *pages = yyjson_obj_get(ev, "pages");
            if (pages && yyjson_is_arr(pages)) {
                size_t pn = yyjson_arr_size(pages);
                ed->pages = (RpgEventPage *)calloc(pn, sizeof(RpgEventPage));
                ed->page_count = (int)pn;
                size_t pi, pm; yyjson_val *pg;
                yyjson_arr_foreach(pages, pi, pm, pg) {
                    RpgEventPage *dp = &ed->pages[pi];
                    yyjson_val *cond = yyjson_obj_get(pg, "conditions");
                    if (cond) {
                        dp->sw1_valid = get_bool(cond, "switch1Valid", false);
                        dp->sw1_id = get_int(cond, "switch1Id", 1);
                        dp->sw2_valid = get_bool(cond, "switch2Valid", false);
                        dp->sw2_id = get_int(cond, "switch2Id", 1);
                        dp->var_valid = get_bool(cond, "variableValid", false);
                        dp->var_id = get_int(cond, "variableId", 1);
                        dp->var_val = get_int(cond, "variableValue", 0);
                        dp->self_sw_valid = get_bool(cond, "selfSwitchValid", false);
                        yyjson_val *sch = yyjson_obj_get(cond, "selfSwitchCh");
                        dp->self_sw_ch = (sch && yyjson_is_str(sch)) ? yyjson_get_str(sch)[0] : 'A';
                        dp->item_valid = get_bool(cond, "itemValid", false);
                        dp->item_id = get_int(cond, "itemId", 1);
                        dp->actor_valid = get_bool(cond, "actorValid", false);
                        dp->actor_id = get_int(cond, "actorId", 1);
                    }
                    yyjson_val *img = yyjson_obj_get(pg, "image");
                    if (img) {
                        dp->tile_id = get_int(img, "tileId", 0);
                        copy_str(dp->char_name, sizeof(dp->char_name), yyjson_obj_get(img, "characterName"));
                        dp->char_index = get_int(img, "characterIndex", 0);
                        dp->direction = get_int(img, "direction", 2);
                        dp->pattern = get_int(img, "pattern", 1);
                    }
                    dp->move_type = get_int(pg, "moveType", 0);
                    dp->move_speed = get_int(pg, "moveSpeed", 3);
                    dp->move_freq = get_int(pg, "moveFrequency", 3);
                    dp->move_route = yyjson_obj_get(pg, "moveRoute");
                    dp->priority_type = get_int(pg, "priorityType", 1);
                    dp->through = get_bool(pg, "through", false);
                    dp->walk_anime = get_bool(pg, "walkAnime", true);
                    dp->step_anime = get_bool(pg, "stepAnime", false);
                    dp->direction_fix = get_bool(pg, "directionFix", false);
                    dp->trigger = get_int(pg, "trigger", 0);
                    dp->cmds = parse_cmd_list(yyjson_obj_get(pg, "list"), &dp->cmd_count);
                }
            }
            map->events[i] = ed;
        }
    }

    rpg_log_info("Loaded Map%03d (%dx%d, tileset=%d, maxEv=%d) in %.1f ms",
                 map_id, map->width, map->height, map->tileset_id, map->max_event_id, rpg_now_ms() - t0);
    return map;
}

void rpg_data_free_map(RpgMapData *map) {
    if (!map) return;
    free(map->tiles);
    if (map->events) {
        for (int i = 0; i <= map->max_event_id; ++i) {
            RpgMapEventData *ed = map->events[i];
            if (!ed) continue;
            for (int p = 0; p < ed->page_count; ++p) free(ed->pages[p].cmds);
            free(ed->pages);
            free(ed);
        }
        free(map->events);
    }
    if (map->doc) yyjson_doc_free(map->doc);
    free(map);
}

int rpg_cmd_int(const RpgCmd *cmd, size_t idx, int def) {
    if (!cmd || !cmd->params) return def;
    yyjson_val *v = yyjson_arr_get(cmd->params, idx);
    if (!v) return def;
    if (yyjson_is_int(v)) return (int)yyjson_get_sint(v);
    if (yyjson_is_num(v)) return (int)yyjson_get_num(v);
    return def;
}

const char *rpg_cmd_str(const RpgCmd *cmd, size_t idx, const char *def) {
    if (!cmd || !cmd->params) return def;
    yyjson_val *v = yyjson_arr_get(cmd->params, idx);
    return (v && yyjson_is_str(v)) ? yyjson_get_str(v) : def;
}

bool rpg_cmd_bool(const RpgCmd *cmd, size_t idx, bool def) {
    if (!cmd || !cmd->params) return def;
    yyjson_val *v = yyjson_arr_get(cmd->params, idx);
    return (v && yyjson_is_bool(v)) ? yyjson_get_bool(v) : def;
}

static RpgTexture *load_img_folder(const char *folder, const char *name) {
    if (!name || !name[0]) return NULL;
    char path[160];
    snprintf(path, sizeof(path), "img/%s/%s.png", folder, name);
    return rpg_gfx_get_texture(path, false);
}

RpgTexture *rpg_image_load_tileset(const char *name)   { return load_img_folder("tilesets", name); }
RpgTexture *rpg_image_load_character(const char *name) { return load_img_folder("characters", name); }
RpgTexture *rpg_image_load_picture(const char *name)   { return load_img_folder("pictures", name); }
RpgTexture *rpg_image_load_face(const char *name)      { return load_img_folder("faces", name); }
RpgTroopData *rpg_data_load_troop(int troop_id) {
    char path[64];
    snprintf(path, sizeof(path), "data/troops/%d.json", troop_id);
    yyjson_doc *doc = load_json_asset(path);
    if (!doc) return NULL;

    yyjson_val *r = yyjson_doc_get_root(doc);
    RpgTroopData *tr = (RpgTroopData *)calloc(1, sizeof(RpgTroopData));
    if (!tr) { yyjson_doc_free(doc); return NULL; }
    tr->id = troop_id;
    tr->doc = doc;
    copy_str(tr->name, sizeof(tr->name), yyjson_obj_get(r, "name"));

    yyjson_val *mems = yyjson_obj_get(r, "members");
    if (mems && yyjson_is_arr(mems)) {
        size_t i, m; yyjson_val *mv;
        yyjson_arr_foreach(mems, i, m, mv) {
            if (tr->member_count < 12) {
                RpgTroopMemberData *tm = &tr->members[tr->member_count++];
                tm->enemy_id = get_int(mv, "enemyId", 1);
                tm->x = get_int(mv, "x", 408);
                tm->y = get_int(mv, "y", 400);
                tm->hidden = get_bool(mv, "hidden", false);
            }
        }
    }

    yyjson_val *pages = yyjson_obj_get(r, "pages");
    if (pages && yyjson_is_arr(pages)) {
        size_t pn = yyjson_arr_size(pages);
        tr->pages = (RpgTroopPageData *)calloc(pn, sizeof(RpgTroopPageData));
        tr->page_count = (int)pn;
        size_t pi, pm; yyjson_val *pg;
        yyjson_arr_foreach(pages, pi, pm, pg) {
            RpgTroopPageData *dp = &tr->pages[pi];
            dp->span = get_int(pg, "span", 0);
            yyjson_val *c = yyjson_obj_get(pg, "conditions");
            if (c) {
                dp->turn_ending = get_bool(c, "turnEnding", false);
                dp->turn_valid = get_bool(c, "turnValid", false);
                dp->turn_a = get_int(c, "turnA", 0);
                dp->turn_b = get_int(c, "turnB", 0);
                dp->enemy_valid = get_bool(c, "enemyValid", false);
                dp->enemy_index = get_int(c, "enemyIndex", 0);
                dp->enemy_hp = get_int(c, "enemyHp", 50);
                dp->actor_valid = get_bool(c, "actorValid", false);
                dp->actor_id = get_int(c, "actorId", 1);
                dp->actor_hp = get_int(c, "actorHp", 50);
                dp->switch_valid = get_bool(c, "switchValid", false);
                dp->switch_id = get_int(c, "switchId", 1);
            }
            dp->cmds = parse_cmd_list(yyjson_obj_get(pg, "list"), &dp->cmd_count);
        }
    }

    rpg_log_info("Loaded Troop %d (%s, members=%d, pages=%d)", troop_id, tr->name, tr->member_count, tr->page_count);
    return tr;
}

void rpg_data_free_troop(RpgTroopData *troop) {
    if (!troop) return;
    if (troop->pages) {
        for (int i = 0; i < troop->page_count; ++i) free(troop->pages[i].cmds);
        free(troop->pages);
    }
    if (troop->doc) yyjson_doc_free(troop->doc);
    free(troop);
}

RpgTexture *rpg_image_load_title1(const char *name)      { return load_img_folder("titles1", name); }
RpgTexture *rpg_image_load_title2(const char *name)      { return load_img_folder("titles2", name); }
RpgTexture *rpg_image_load_parallax(const char *name)    { return load_img_folder("parallaxes", name); }
RpgTexture *rpg_image_load_enemy(const char *name)       { return load_img_folder("enemies", name); }
RpgTexture *rpg_image_load_battleback1(const char *name) { return load_img_folder("battlebacks1", name); }
RpgTexture *rpg_image_load_battleback2(const char *name) { return load_img_folder("battlebacks2", name); }
RpgTexture *rpg_image_load_system(const char *name)      { return load_img_folder("system", name); }
