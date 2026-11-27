#include "rpg_core.h"
#include "rpg_objects.h"
#include "rpg_scenes.h"

#include <SDL.h>
#include <stdlib.h>
#include <string.h>

#ifdef PLATFORM_VITA
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
int _newlib_heap_size_user = 128 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 2 * 1024 * 1024;
#endif

static void poll_input(RpgInput *in, bool *running, bool headless) {
    memcpy(in->prev, in->down, sizeof(in->down));
    if (headless) {
        for (int i = 0; i < RPG_BTN_COUNT; ++i) in->hold_frames[i] = in->down[i] ? (in->hold_frames[i] + 1) : 0;
        return;
    }

    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) {
            *running = false;
        } else if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
            bool pressed = (ev.type == SDL_KEYDOWN);
            switch (ev.key.keysym.sym) {
                case SDLK_UP:    case SDLK_w: in->down[RPG_BTN_UP] = pressed; break;
                case SDLK_DOWN:  case SDLK_s: in->down[RPG_BTN_DOWN] = pressed; break;
                case SDLK_LEFT:  case SDLK_a: in->down[RPG_BTN_LEFT] = pressed; break;
                case SDLK_RIGHT: case SDLK_d: in->down[RPG_BTN_RIGHT] = pressed; break;
                case SDLK_z: case SDLK_RETURN: case SDLK_SPACE: in->down[RPG_BTN_OK] = pressed; break;
                case SDLK_x: case SDLK_BACKSPACE: in->down[RPG_BTN_CANCEL] = pressed; break;
                case SDLK_LSHIFT: case SDLK_RSHIFT: in->down[RPG_BTN_DASH] = pressed; break;
                case SDLK_ESCAPE: in->down[RPG_BTN_MENU] = pressed; break;
                default: break;
            }
        }
    }

#ifdef PLATFORM_VITA
    SceCtrlData pad;
    if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0) {
        in->down[RPG_BTN_UP]     = ((pad.buttons & SCE_CTRL_UP) != 0)    || (pad.ly < 80);
        in->down[RPG_BTN_DOWN]   = ((pad.buttons & SCE_CTRL_DOWN) != 0)  || (pad.ly > 176);
        in->down[RPG_BTN_LEFT]   = ((pad.buttons & SCE_CTRL_LEFT) != 0)  || (pad.lx < 80);
        in->down[RPG_BTN_RIGHT]  = ((pad.buttons & SCE_CTRL_RIGHT) != 0) || (pad.lx > 176);
        in->down[RPG_BTN_OK]     = (pad.buttons & SCE_CTRL_CROSS) != 0;
        in->down[RPG_BTN_CANCEL] = (pad.buttons & SCE_CTRL_CIRCLE) != 0;
        in->down[RPG_BTN_DASH]   = (pad.buttons & SCE_CTRL_SQUARE) != 0;
        in->down[RPG_BTN_MENU]   = (pad.buttons & (SCE_CTRL_TRIANGLE | SCE_CTRL_START)) != 0;
    }
#endif

    for (int i = 0; i < RPG_BTN_COUNT; ++i) {
        in->hold_frames[i] = in->down[i] ? (in->hold_frames[i] + 1) : 0;
    }
}

int main(int argc, char **argv) {
    const char *game_dir = NULL;
    const char *pak_path = NULL;
    bool headless = false;
    int max_frames = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--headless") == 0) headless = true;
        else if (strcmp(argv[i], "--game-dir") == 0 && i + 1 < argc) game_dir = argv[++i];
        else if (strcmp(argv[i], "--pak") == 0 && i + 1 < argc) pak_path = argv[++i];
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) max_frames = atoi(argv[++i]);
    }

    double t_boot = rpg_now_ms();
    rpg_platform_init(game_dir, pak_path);
    rpg_log_info("Fear & Hunger Pure-C Engine starting...");

    if (!headless && SDL_Init(0) < 0) {
        rpg_log_error("SDL_Init(0) failed: %s", SDL_GetError());
#ifdef PLATFORM_VITA
        sceKernelExitProcess(1);
#endif
        return 1;
    }

#ifdef PLATFORM_VITA
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
#endif

    if (!rpg_gfx_init(headless)) {
        rpg_platform_shutdown();
#ifdef PLATFORM_VITA
        sceKernelExitProcess(1);
#endif
        return 1;
    }

    RpgGame *game = (RpgGame *)calloc(1, sizeof(RpgGame));
    if (!game || !rpg_scene_init(game)) {
        rpg_log_error("rpg_scene_init failed");
        free(game);
        rpg_gfx_shutdown();
        rpg_platform_shutdown();
#ifdef PLATFORM_VITA
        sceKernelExitProcess(1);
#endif
        return 1;
    }

    rpg_log_info("Ready in %.1f ms!", rpg_now_ms() - t_boot);

    RpgInput input;
    memset(&input, 0, sizeof(input));
    bool running = true;
    int frame = 0;
    double fps_t0 = rpg_now_ms();
    float cur_fps = 60.0f;

    while (running) {
        double f0 = rpg_now_ms();
        poll_input(&input, &running, headless);

        /* In headless smoke test, auto-press OK on frame 5 to test New Game -> Map010 */
        if (headless && frame == 5) input.down[RPG_BTN_OK] = true;
        if (headless && frame == 6) input.down[RPG_BTN_OK] = false;

        rpg_scene_update(game, &input);

        rpg_gfx_begin_frame();
        rpg_scene_render(game, cur_fps);
        rpg_gfx_end_frame();

        ++frame;
        if (frame % 60 == 0) {
            double now = rpg_now_ms();
            double dt = (now - fps_t0) / 1000.0;
            cur_fps = dt > 0.0 ? (float)(60.0 / dt) : 60.0f;
            rpg_log_info("C-Engine Heartbeat: frame=%d fps=%.1f scene=%d map=%d",
                        frame, cur_fps, (int)game->scene, game->map ? game->map->id : 0);
            fps_t0 = now;
        }

        if (!headless) {
            double fdt = rpg_now_ms() - f0;
            if (fdt < 16.0) SDL_Delay((uint32_t)(16.0 - fdt));
        }

        if (max_frames > 0 && frame >= max_frames) break;
    }

    rpg_scene_shutdown(game);
    free(game);
    rpg_gfx_shutdown();
    if (!headless) SDL_Quit();
    rpg_platform_shutdown();
#ifdef PLATFORM_VITA
    sceKernelExitProcess(0);
#endif
    return 0;
}
