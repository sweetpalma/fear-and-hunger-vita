#ifndef RPG_CORE_H
#define RPG_CORE_H

#include <SDL.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RPG_SCREEN_W 816
#define RPG_SCREEN_H 624

/* --- Input (mirrors rpg_core.js Input) --- */
typedef enum {
    RPG_BTN_UP = 0,
    RPG_BTN_DOWN,
    RPG_BTN_LEFT,
    RPG_BTN_RIGHT,
    RPG_BTN_OK,
    RPG_BTN_CANCEL,
    RPG_BTN_DASH,
    RPG_BTN_MENU,
    RPG_BTN_COUNT
} RpgButton;

typedef struct {
    bool down[RPG_BTN_COUNT];
    bool prev[RPG_BTN_COUNT];
    int hold_frames[RPG_BTN_COUNT];
} RpgInput;

bool rpg_input_down(const RpgInput *in, RpgButton b);
bool rpg_input_triggered(const RpgInput *in, RpgButton b);
bool rpg_input_repeated(const RpgInput *in, RpgButton b);

/* --- Platform & FHPAK001 VFS --- */
void rpg_platform_init(const char *game_dir_override, const char *pak_override);
void rpg_platform_shutdown(void);
double rpg_now_ms(void);
void rpg_log_info(const char *fmt, ...);
void rpg_log_error(const char *fmt, ...);
uint8_t *rpg_read_asset(const char *rel_path, size_t *out_size);
bool rpg_asset_exists(const char *rel_path);
bool rpg_save_write(int slot, const void *data, size_t size);
uint8_t *rpg_save_read(int slot, size_t *out_size);
bool rpg_save_exists(int slot);

/* --- Graphics, Texture Cache & GPU Font Atlas (mirrors rpg_core.js Graphics/Bitmap/Window) --- */
typedef struct {
    SDL_Texture *tex;
    int w;
    int h;
    uint32_t last_frame;
    size_t bytes;
    bool keep_resident;
    char key[160];
} RpgTexture;

bool rpg_gfx_init(bool headless);
void rpg_gfx_shutdown(void);
void rpg_gfx_begin_frame(void);
void rpg_gfx_end_frame(void);

RpgTexture *rpg_gfx_get_texture(const char *rel_path, bool keep_resident);
void rpg_gfx_evict_non_resident(void);

void rpg_gfx_draw_tex(RpgTexture *t, int sx, int sy, int sw, int sh,
                      float dx, float dy, float dw, float dh, uint8_t alpha);
void rpg_gfx_draw_tex_blend(RpgTexture *t, int sx, int sy, int sw, int sh,
                            float dx, float dy, float dw, float dh, uint8_t alpha, int blend_mode);
void rpg_gfx_draw_tex_opaque(RpgTexture *t, int sx, int sy, int sw, int sh,
                             float dx, float dy, float dw, float dh);
void rpg_gfx_fill_rect(float x, float y, float w, float h,
                       uint8_t r, uint8_t g, uint8_t b, uint8_t a);

bool rpg_gfx_load_font(const char *rel_path, float pixel_height);
float rpg_gfx_measure_text(const char *utf8);
void rpg_gfx_draw_text(const char *utf8, float x, float y,
                       uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void rpg_gfx_draw_text_aligned(const char *utf8, float x, float y, float max_w, int align,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a);

void rpg_gfx_draw_window(float x, float y, float w, float h, uint8_t opacity);
void rpg_gfx_draw_cursor(float x, float y, float w, float h, uint8_t alpha);
void rpg_gfx_draw_icon(int icon_index, float x, float y);

#endif /* RPG_CORE_H */
