#ifndef RPG_WINDOWS_H
#define RPG_WINDOWS_H

/* Mirrors rpg_windows.js:
 * Window_TitleCommand, Window_Message, Window_ChoiceList, Window_NameEdit,
 * Window_MenuCommand, Window_MenuStatus, Window_ItemList, Window_SkillList,
 * Window_EquipSlot, Window_SavefileList, GabWindow, HUD
 */

#include "rpg_objects.h"

void rpg_window_title_command_draw(const RpgGame *g);
void rpg_window_name_draw(const RpgGame *g);
void rpg_window_message_draw(const RpgGame *g);
void rpg_window_gab_draw(const RpgGame *g);
void rpg_window_hud_draw(const RpgGame *g, float current_fps);

void rpg_window_menu_draw(const RpgGame *g);
void rpg_window_item_draw(const RpgGame *g);
void rpg_window_skill_draw(const RpgGame *g);
void rpg_window_equip_draw(const RpgGame *g);
void rpg_window_savefile_draw(const RpgGame *g, bool is_save);
void rpg_window_battle_draw(const RpgGame *g);
void rpg_window_gameover_draw(const RpgGame *g);

#endif /* RPG_WINDOWS_H */
