#ifndef RPG_MANAGERS_H
#define RPG_MANAGERS_H

/* Mirrors rpg_managers.js: DataManager & ImageManager */

#include "rpg_core.h"
#include "yyjson.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char game_title[128];
    char title1_name[64];
    char title2_name[64];
    char hp_name[24];
    char mp_name[24];
    char equip_types[6][24];
    int start_map_id;
    int start_x;
    int start_y;
    bool opt_transparent;
    int num_switches;
    int num_variables;
    int party_members[8];
    int party_count;
} RpgSystemData;

typedef struct {
    int id;
    int mode;
    char names[9][64];
    uint16_t *flags;
    int flags_count;
} RpgTilesetData;

typedef struct {
    int id;
    char name[64];
    char char_name[64];
    int char_index;
    char face_name[64];
    int face_index;
    int class_id;
    int initial_level;
    int equips[5];
} RpgActorData;

typedef struct {
    int code;
    int data_id;
    float value1;
    float value2;
} RpgEffect;

typedef struct {
    int type; /* 0=none, 1=HP dmg, 2=MP dmg, 3=HP rec, 4=MP rec, 5=HP drain, 6=MP drain */
    int variance;
    bool critical;
    char formula[96];
} RpgDamageData;

typedef struct {
    int id;
    char name[64];
    char description[192];
    int icon_index;
    int itype_id;
    bool consumable;
    int occasion; /* 0=always, 1=battle, 2=menu, 3=never */
    int scope;    /* 0=none, 1=1 enemy, 2=all enemies, 7=1 ally, 8=all allies, 11=user */
    int price;
    RpgDamageData damage;
    RpgEffect effects[6];
    int effect_count;
} RpgItemData;

typedef struct {
    int id;
    char name[64];
    char description[192];
    int icon_index;
    int etype_id; /* 1=weapon, 2=shield, 3=head, 4=body, 5=accessory */
    int price;
    int params[8]; /* mhp, mmp, atk, def, mat, mdf, agi, luk */
} RpgEquipData;

typedef struct {
    int id;
    char name[64];
    char description[192];
    int icon_index;
    int stype_id;
    int mp_cost;
    int tp_cost;
    int occasion;
    int scope;
    RpgDamageData damage;
    RpgEffect effects[6];
    int effect_count;
} RpgSkillData;

typedef struct {
    int skill_id;
    int rating;
    int cond_type;
    float cond_p1;
    float cond_p2;
} RpgEnemyAction;

typedef struct {
    int id;
    char name[64];
    char battler_name[64];
    int params[8];
    int exp;
    int gold;
    RpgEnemyAction actions[16];
    int action_count;
} RpgEnemyData;

typedef struct {
    int code;
    int indent;
    yyjson_val *params;
} RpgCmd;

typedef struct {
    int enemy_id;
    int x;
    int y;
    bool hidden;
} RpgTroopMemberData;

typedef struct {
    int span; /* 0=battle, 1=turn, 2=moment */
    bool turn_ending;
    bool turn_valid; int turn_a; int turn_b;
    bool enemy_valid; int enemy_index; int enemy_hp;
    bool actor_valid; int actor_id; int actor_hp;
    bool switch_valid; int switch_id;
    RpgCmd *cmds;
    int cmd_count;
} RpgTroopPageData;

typedef struct {
    int id;
    char name[64];
    RpgTroopMemberData members[12];
    int member_count;
    RpgTroopPageData *pages;
    int page_count;
    yyjson_doc *doc;
} RpgTroopData;

typedef struct {
    int id;
    char name[64];
    int icon_index;
    int restriction;
    int priority;
} RpgStateData;

typedef struct {
    int id;
    char name[64];
    int exp_params[4];
    int params[8][100];
} RpgClassData;

typedef struct {
    bool sw1_valid; int sw1_id;
    bool sw2_valid; int sw2_id;
    bool var_valid; int var_id; int var_val;
    bool self_sw_valid; char self_sw_ch;
    bool item_valid; int item_id;
    bool actor_valid; int actor_id;

    int tile_id;
    char char_name[64];
    int char_index;
    int direction;
    int pattern;

    int move_type;
    int move_speed;
    int move_freq;
    yyjson_val *move_route;
    int priority_type;
    bool through;
    bool walk_anime;
    bool step_anime;
    bool direction_fix;
    int trigger;

    RpgCmd *cmds;
    int cmd_count;
} RpgEventPage;

typedef struct {
    int id;
    int x;
    int y;
    char name[64];
    RpgEventPage *pages;
    int page_count;
} RpgMapEventData;

typedef struct {
    int id;
    int width;
    int height;
    int tileset_id;
    int scroll_type;
    char parallax_name[64];
    bool parallax_loop_x;
    bool parallax_loop_y;
    int parallax_sx;
    int parallax_sy;
    bool parallax_show;
    char battleback1_name[64];
    char battleback2_name[64];
    uint16_t *tiles;
    RpgMapEventData **events;
    int max_event_id;
    yyjson_doc *doc;
} RpgMapData;

typedef struct {
    int id;
    int trigger;
    int switch_id;
    char name[64];
    yyjson_doc *doc;
    RpgCmd *cmds;
    int cmd_count;
    bool loaded;
} RpgCommonEventData;

typedef struct {
    RpgSystemData sys;
    RpgTilesetData *tilesets;
    int tileset_count;
    RpgActorData *actors;
    int actor_count;
    RpgItemData *items;
    int item_count;
    RpgEquipData *weapons;
    int weapon_count;
    RpgEquipData *armors;
    int armor_count;
    RpgSkillData *skills;
    int skill_count;
    RpgStateData *states;
    int state_count;
    RpgClassData *classes;
    int class_count;
    RpgEnemyData *enemies;
    int enemy_count;
    RpgCommonEventData *common_events;
    int common_event_count;
} RpgDatabase;

/* DataManager */
bool rpg_data_load_database(RpgDatabase *db);
void rpg_data_free_database(RpgDatabase *db);
const RpgCommonEventData *rpg_data_get_common_event(RpgDatabase *db, int id);
RpgMapData *rpg_data_load_map(int map_id);
void rpg_data_free_map(RpgMapData *map);
RpgTroopData *rpg_data_load_troop(int troop_id);
void rpg_data_free_troop(RpgTroopData *troop);

int rpg_cmd_int(const RpgCmd *cmd, size_t idx, int def);
const char *rpg_cmd_str(const RpgCmd *cmd, size_t idx, const char *def);
bool rpg_cmd_bool(const RpgCmd *cmd, size_t idx, bool def);

/* ImageManager helpers */
RpgTexture *rpg_image_load_tileset(const char *name);
RpgTexture *rpg_image_load_character(const char *name);
RpgTexture *rpg_image_load_picture(const char *name);
RpgTexture *rpg_image_load_face(const char *name);
RpgTexture *rpg_image_load_title1(const char *name);
RpgTexture *rpg_image_load_title2(const char *name);
RpgTexture *rpg_image_load_parallax(const char *name);
RpgTexture *rpg_image_load_enemy(const char *name);
RpgTexture *rpg_image_load_battleback1(const char *name);
RpgTexture *rpg_image_load_battleback2(const char *name);
RpgTexture *rpg_image_load_system(const char *name);

#endif /* RPG_MANAGERS_H */
