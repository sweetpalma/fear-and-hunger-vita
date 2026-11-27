#ifndef RPG_SCENES_H
#define RPG_SCENES_H

/* Mirrors rpg_scenes.js: SceneManager, Scene_Title, Scene_Map, Scene_Name */

#include "rpg_objects.h"

bool rpg_scene_init(RpgGame *g);
void rpg_scene_shutdown(RpgGame *g);
void rpg_scene_update(RpgGame *g, const RpgInput *in);
void rpg_scene_render(const RpgGame *g, float current_fps);

#endif /* RPG_SCENES_H */
