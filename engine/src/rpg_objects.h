#ifndef RPG_OBJECTS_H
#define RPG_OBJECTS_H

/* Mirrors rpg_objects.js:
 * Game_Switches, Game_Variables, Game_SelfSwitches, Game_Screen/Picture,
 * Game_Message, Game_Party, Game_Player, Game_Event, Game_Map, Game_Interpreter
 */

#include "rpg_managers.h"
#include <stdbool.h>
#include <stdint.h>

#define RPG_MAX_SWITCHES 5000
#define RPG_MAX_VARS     5000
#define RPG_MAX_ITEMS    512
#define RPG_MAX_WEAPONS  128
#define RPG_MAX_ARMORS   128
#define RPG_MAX_ACTORS   48
#define RPG_MAX_STATES   128
#define RPG_MAX_ACTOR_SKILLS 64
#define RPG_SAVE_SLOTS   6
#define RPG_MAX_PICTURES 100
#define RPG_MAX_CHOICES  12
#define RPG_MAX_SELF_SW  1024
#define RPG_INTERP_DEPTH 8

typedef enum {
    RPG_SCENE_TITLE = 0,
    RPG_SCENE_MAP,
    RPG_SCENE_NAME,
    RPG_SCENE_MENU,
    RPG_SCENE_ITEM,
    RPG_SCENE_SKILL,
    RPG_SCENE_EQUIP,
    RPG_SCENE_SAVE,
    RPG_SCENE_LOAD,
    RPG_SCENE_BATTLE,
    RPG_SCENE_GAMEOVER
} RpgSceneType;

typedef enum {
    RPG_BPHASE_START = 0,
    RPG_BPHASE_ACTOR_CMD,
    RPG_BPHASE_TARGET_ENEMY,
    RPG_BPHASE_SKILL,
    RPG_BPHASE_ITEM,
    RPG_BPHASE_TURN_EXEC,
    RPG_BPHASE_TURN_END,
    RPG_BPHASE_END
} RpgBattlePhase;

typedef struct {
    int enemy_id;
    int x, y;
    bool hidden;
    int hp, mp;
    uint8_t states[RPG_MAX_STATES];
    int flash_timer;
} RpgBattleEnemy;

typedef struct {
    bool is_enemy;
    int index;
    int kind; /* 0=attack, 1=skill, 2=item, 3=guard, 4=run */
    int skill_id;
    int item_id;
    int target_idx;
    int speed;
} RpgBattleAction;

typedef struct {
    int id;
    char name[64];
    char char_name[64];
    int char_index;
    char face_name[64];
    int face_index;
    int class_id;
    int level;
    int exp;
    int hp;
    int mp;
    int tp;
    int equips[5]; /* [0]=weapon id, [1..4]=armor id */
    uint8_t states[RPG_MAX_STATES];
    int skills[RPG_MAX_ACTOR_SKILLS];
    int skill_count;
} RpgActorState;

typedef struct {
    bool active;
    char name[64];
    int origin; /* 0=top-left, 1=center */
    float x, y;
    float scale_x, scale_y;
    float opacity;
    int blend_mode; /* 0=normal, 1=add, 2=multiply */
    float target_x, target_y, target_sx, target_sy, target_op;
    int move_duration;
} RpgPicture;

typedef struct {
    yyjson_val *list;
    int index;
    bool active;
    bool forcing;
    bool repeat;
    bool skippable;
    int wait_count;
} RpgMoveRouteState;

typedef struct {
    const RpgCmd *cmds;
    int cmd_count;
    int index;
    int branch[32]; /* choice / conditional result per indent */
} RpgInterpFrame;

typedef struct {
    bool active;
    int event_id;
    int wait_count;
    bool wait_for_message;
    bool wait_for_battle;
    int wait_route_char_id; /* 0=none, -1=player, >0=event_id */
    RpgInterpFrame stack[RPG_INTERP_DEPTH];
    int depth;
} RpgInterpreter;

typedef struct {
    bool active;
    RpgTroopData *troop;
    RpgBattleEnemy enemies[12];
    int enemy_count;
    bool page_ran[64];
    RpgInterpreter interp;
    bool can_escape;
    bool can_lose;
    int result; /* 0=win, 1=escape, 2=lose */
    int turn_count;
    RpgBattlePhase phase;
    int input_actor_idx;
    int cmd_cursor;
    int target_cursor;
    int list_cursor;
    int list_scroll;
    RpgBattleAction actor_actions[8];
    RpgBattleAction queue[24];
    int queue_count;
    int queue_idx;
    bool guarding[8];
    char log_line[160];
    int log_timer;
} RpgBattleState;

typedef struct {
    int id;
    int x, y;
    float real_x, real_y;
    int direction; /* 2=down, 4=left, 6=right, 8=up */
    int pattern;
    float anime_count;
    int active_page;
    bool erased;
    bool through;
    bool transparent;
    bool walk_anime;
    bool step_anime;
    bool direction_fix;
    uint8_t opacity;
    int blend_mode;
    int move_type;
    int move_speed;
    int move_freq;
    int stop_count;
    int jump_peak;
    int jump_count;
    RpgMoveRouteState route;
    char char_name[64];
    int char_index;
    int tile_id;
    int priority_type;
    RpgInterpreter parallel;
} RpgEventState;

typedef struct {
    int x, y;
    float real_x, real_y;
    int direction;
    int pattern;
    float anime_count;
    int move_speed;
    int move_freq;
    bool through;
    bool transparent;
    bool walk_anime;
    bool step_anime;
    bool direction_fix;
    uint8_t opacity;
    int blend_mode;
    int jump_peak;
    int jump_count;
    RpgMoveRouteState route;
    char char_name[64];
    int char_index;
} RpgPlayerState;

typedef struct {
    bool active;
    char lines[4][256];
    int line_count;
    char face_name[64];
    int face_index;
    int background; /* 0=window, 1=dim, 2=transparent */
    int position;   /* 0=top, 1=middle, 2=bottom */

    bool has_choices;
    char choices[RPG_MAX_CHOICES][128];
    int choice_count;
    int choice_index;
    int choice_cancel_type;
    int choice_result;
    bool choice_done;
} RpgMessageState;

typedef struct {
    int map_id;
    int event_id;
    char ch;
    bool val;
} RpgSelfSwitchEntry;

typedef struct {
    RpgDatabase db;
    RpgSceneType scene;

    /* Title, Name & Menu UI state */
    int title_cursor;
    int name_actor_id;
    int name_max_len;
    char name_buf[32];
    int name_cursor_x;
    int name_cursor_y;
    bool menu_enabled;
    int menu_cursor;
    int menu_actor_idx;
    int menu_list_cursor;
    int menu_list_scroll;
    int menu_sub_mode;
    int menu_target_idx;
    RpgSceneType return_scene;

    /* Core RPG state (Game_Switches, Game_Variables, Game_Party, Game_Actors) */
    uint8_t switches[RPG_MAX_SWITCHES];
    int32_t vars[RPG_MAX_VARS];
    int16_t items[RPG_MAX_ITEMS];
    int16_t weapons[RPG_MAX_WEAPONS];
    int16_t armors[RPG_MAX_ARMORS];
    int party[8];
    int party_count;
    int gold;
    RpgActorState actors[RPG_MAX_ACTORS];

    RpgSelfSwitchEntry self_sw[RPG_MAX_SELF_SW];
    int self_sw_count;

    /* Game_Screen */
    float fade_opacity; /* 0=clear, 255=black */
    float fade_target;
    int fade_speed;
    float tone[4];      /* r, g, b, gray (-255..255) */
    float tone_target[4];
    int tone_duration;
    uint8_t flash_r, flash_g, flash_b;
    float flash_alpha;
    int flash_duration;
    float shake_power;
    float shake_speed;
    int shake_duration;
    float shake_x;
    int shake_dir;
    RpgPicture pictures[RPG_MAX_PICTURES + 1];

    /* GabWindow (YEP_GabWindow plugin — 7,600+ uses in Fear & Hunger) */
    char gab_pending[256];
    char gab_text[256];
    int gab_timer;

    /* Game_Map */
    RpgMapData *map;
    RpgEventState *ev_states; /* indexed 0..map->max_event_id */
    int ev_state_count;
    bool map_needs_refresh;
    float display_x;
    float display_y;
    float parallax_x;
    float parallax_y;
    int tile_anim_count;
    int tile_anim_frame;

    /* Active parallel common event interpreters */
    RpgInterpreter *ce_interps;
    int ce_interp_count;

    /* Game_Player, Game_Interpreter, Game_Message, BattleManager */
    RpgPlayerState player;
    RpgInterpreter main_interp;
    RpgMessageState msg;
    RpgBattleState battle;

    /* Pending transfer */
    bool transfer_pending;
    int transfer_map_id;
    int transfer_x;
    int transfer_y;
    int transfer_dir;

    /* Frame counter */
    uint32_t frame_count;
} RpgGame;

/* Game lifecycle & map setup */
bool rpg_game_init(RpgGame *g);
void rpg_game_shutdown(RpgGame *g);
void rpg_game_new_game(RpgGame *g);
void rpg_game_goto_title(RpgGame *g);
void rpg_game_load_map(RpgGame *g, int map_id, int px, int py, int dir);

/* Game_Switches, Game_Variables, Game_SelfSwitches, Game_Party */
bool rpg_game_get_switch(const RpgGame *g, int id);
void rpg_game_set_switch(RpgGame *g, int id, bool val);
int rpg_game_get_var(const RpgGame *g, int id);
void rpg_game_set_var(RpgGame *g, int id, int val);
bool rpg_game_get_self_switch(const RpgGame *g, int map_id, int ev_id, char ch);
void rpg_game_set_self_switch(RpgGame *g, int map_id, int ev_id, char ch, bool val);
bool rpg_game_party_has_actor(const RpgGame *g, int actor_id);

/* Game_Actor & Inventory */
int rpg_actor_param(const RpgGame *g, int actor_id, int param_id);
void rpg_actor_change_hp(RpgGame *g, int actor_id, int delta, bool allow_death);
void rpg_actor_change_mp(RpgGame *g, int actor_id, int delta);
void rpg_actor_add_state(RpgGame *g, int actor_id, int state_id);
void rpg_actor_remove_state(RpgGame *g, int actor_id, int state_id);
bool rpg_actor_has_state(const RpgGame *g, int actor_id, int state_id);
void rpg_actor_learn_skill(RpgGame *g, int actor_id, int skill_id);
void rpg_actor_forget_skill(RpgGame *g, int actor_id, int skill_id);
bool rpg_actor_has_skill(const RpgGame *g, int actor_id, int skill_id);
void rpg_actor_recover_all(RpgGame *g, int actor_id);
void rpg_actor_change_equip(RpgGame *g, int actor_id, int slot, int item_id);
bool rpg_game_use_item(RpgGame *g, int item_id, int target_actor_id);
bool rpg_game_use_skill(RpgGame *g, int actor_id, int skill_id, int target_actor_id);

/* StorageManager (Save / Load) */
bool rpg_game_save_slot(const RpgGame *g, int slot);
bool rpg_game_load_slot(RpgGame *g, int slot);
bool rpg_game_save_slot_info(int slot, char *out_summary, size_t out_sz);

/* BattleManager & Game_Troop */
bool rpg_battle_start(RpgGame *g, int troop_id, bool can_escape, bool can_lose);
void rpg_battle_end(RpgGame *g, int result);
void rpg_battle_update(RpgGame *g, const RpgInput *in);
bool rpg_battle_enemy_alive(const RpgBattleEnemy *e);

/* Game_Map & Game_Player */
bool rpg_game_can_pass(const RpgGame *g, int x, int y, int dir, bool is_player, int ignore_ev_id);
void rpg_game_refresh_map(RpgGame *g);
void rpg_game_center_camera(RpgGame *g);
void rpg_game_update_screen(RpgGame *g);
void rpg_game_update_pictures(RpgGame *g);
void rpg_game_update_events(RpgGame *g);
void rpg_game_update_player(RpgGame *g, const RpgInput *in);

/* Game_Interpreter */
void rpg_interp_setup(RpgInterpreter *it, const RpgCmd *cmds, int cmd_count, int event_id);
void rpg_interp_update(RpgGame *g, RpgInterpreter *it, const RpgInput *in);

#endif /* RPG_OBJECTS_H */
