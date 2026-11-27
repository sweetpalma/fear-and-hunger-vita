#include "rpg_core.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef PLATFORM_VITA
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#endif

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#ifdef USE_LIBPNG
#include <png.h>
#endif

/* =========================================================================
 * Input
 * ========================================================================= */
bool rpg_input_down(const RpgInput *in, RpgButton b) { return in->down[b]; }
bool rpg_input_triggered(const RpgInput *in, RpgButton b) { return in->down[b] && !in->prev[b]; }
bool rpg_input_repeated(const RpgInput *in, RpgButton b) {
    if (!in->down[b]) return false;
    if (!in->prev[b]) return true;
    int f = in->hold_frames[b];
    return f >= 24 && ((f - 24) % 6 == 0);
}

/* =========================================================================
 * Platform & FHPAK001 VFS
 * ========================================================================= */
typedef struct {
    char *path;
    uint64_t offset;
    uint64_t size;
    uint32_t hash;
    int next;
} PakEntry;

#define PAK_BUCKETS 8192

static char g_game_dir[512];
static FILE *g_log_file = NULL;
static FILE *g_pak_file = NULL;
static PakEntry *g_pak_entries = NULL;
static uint32_t g_pak_count = 0;
static int g_pak_buckets[PAK_BUCKETS];

static uint32_t fnv1a(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

#ifdef PLATFORM_VITA
static void ensure_dir(const char *path) {
    char tmp[512];
    size_t len = strlen(path);
    if (len >= sizeof(tmp)) return;
    memcpy(tmp, path, len + 1);
    for (size_t i = 1; i < len; ++i) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            sceIoMkdir(tmp, 0777);
            tmp[i] = '/';
        }
    }
    sceIoMkdir(tmp, 0777);
}
#endif

static bool mount_pak(const char *pak_path) {
    FILE *f = fopen(pak_path, "rb");
    if (!f) return false;

    char magic[8];
    uint32_t count = 0, reserved = 0;
    uint64_t toc_offset = 0;

    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "FHPAK001", 8) != 0 ||
        fread(&count, 4, 1, f) != 1 ||
        fread(&reserved, 4, 1, f) != 1 ||
        fread(&toc_offset, 8, 1, f) != 1) {
        fclose(f);
        return false;
    }

    if (fseeko(f, (off_t)toc_offset, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }

    for (int i = 0; i < PAK_BUCKETS; ++i) g_pak_buckets[i] = -1;
    g_pak_entries = (PakEntry *)calloc(count, sizeof(PakEntry));
    if (!g_pak_entries) { fclose(f); return false; }

    for (uint32_t i = 0; i < count; ++i) {
        uint16_t plen = 0;
        if (fread(&plen, 2, 1, f) != 1) goto fail;
        char *p = (char *)malloc((size_t)plen + 1);
        if (!p) goto fail;
        if (plen > 0 && fread(p, 1, plen, f) != plen) { free(p); goto fail; }
        p[plen] = '\0';

        uint64_t off = 0, sz = 0;
        if (fread(&off, 8, 1, f) != 1 || fread(&sz, 8, 1, f) != 1) { free(p); goto fail; }

        uint32_t h = fnv1a(p);
        uint32_t b = h & (PAK_BUCKETS - 1);
        g_pak_entries[i].path = p;
        g_pak_entries[i].offset = off;
        g_pak_entries[i].size = sz;
        g_pak_entries[i].hash = h;
        g_pak_entries[i].next = g_pak_buckets[b];
        g_pak_buckets[b] = (int)i;
    }

    g_pak_file = f;
    g_pak_count = count;
    rpg_log_info("Mounted %s (%u files)", pak_path, count);
    return true;

fail:
    for (uint32_t j = 0; j < count; ++j) free(g_pak_entries[j].path);
    free(g_pak_entries);
    g_pak_entries = NULL;
    fclose(f);
    return false;
}

static const PakEntry *find_pak_entry(const char *rel_path) {
    if (!g_pak_file || !rel_path) return NULL;
    while (rel_path[0] == '.' && rel_path[1] == '/') rel_path += 2;
    uint32_t h = fnv1a(rel_path);
    int idx = g_pak_buckets[h & (PAK_BUCKETS - 1)];
    while (idx >= 0) {
        if (g_pak_entries[idx].hash == h && strcmp(g_pak_entries[idx].path, rel_path) == 0) {
            return &g_pak_entries[idx];
        }
        idx = g_pak_entries[idx].next;
    }
    return NULL;
}

void rpg_platform_init(const char *game_dir_override, const char *pak_override) {
#ifdef PLATFORM_VITA
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    ensure_dir("ux0:data/fearandhunger/save");
    g_log_file = fopen("ux0:data/fearandhunger/debug_c.log", "w");
    snprintf(g_game_dir, sizeof(g_game_dir), "%s",
             (game_dir_override && game_dir_override[0]) ? game_dir_override : "ux0:data/fearandhunger/www");
#else
    snprintf(g_game_dir, sizeof(g_game_dir), "%s",
             (game_dir_override && game_dir_override[0]) ? game_dir_override : "build/game_data");
#endif

    if (pak_override && pak_override[0]) {
        mount_pak(pak_override);
    } else {
#ifdef PLATFORM_VITA
        if (!mount_pak("ux0:data/fearandhunger/game.pak")) mount_pak("app0:game.pak");
#else
        if (!mount_pak("build/game.pak")) {
            char alt[560];
            snprintf(alt, sizeof(alt), "%s/game.pak", g_game_dir);
            mount_pak(alt);
        }
#endif
    }
}

void rpg_platform_shutdown(void) {
    if (g_pak_file) { fclose(g_pak_file); g_pak_file = NULL; }
    if (g_pak_entries) {
        for (uint32_t i = 0; i < g_pak_count; ++i) free(g_pak_entries[i].path);
        free(g_pak_entries);
        g_pak_entries = NULL;
        g_pak_count = 0;
    }
    if (g_log_file) { fclose(g_log_file); g_log_file = NULL; }
}

double rpg_now_ms(void) {
#ifdef PLATFORM_VITA
    return (double)sceKernelGetProcessTimeWide() / 1000.0;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    static double t0 = -1.0;
    double cur = (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
    if (t0 < 0.0) t0 = cur;
    return cur - t0;
#endif
}

void rpg_log_info(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (g_log_file) {
        va_list ap2;
        va_copy(ap2, ap);
        vfprintf(g_log_file, fmt, ap2);
        fputc('\n', g_log_file);
        fflush(g_log_file);
        va_end(ap2);
    }
    vfprintf(stdout, fmt, ap);
    fputc('\n', stdout);
    fflush(stdout);
    va_end(ap);
}

void rpg_log_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (g_log_file) {
        va_list ap2;
        va_copy(ap2, ap);
        fprintf(g_log_file, "[ERR] ");
        vfprintf(g_log_file, fmt, ap2);
        fputc('\n', g_log_file);
        fflush(g_log_file);
        va_end(ap2);
    }
    fprintf(stderr, "[ERR] ");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    fflush(stderr);
    va_end(ap);
}

bool rpg_asset_exists(const char *rel_path) {
    if (find_pak_entry(rel_path)) return true;
    char full[768];
    snprintf(full, sizeof(full), "%s/%s", g_game_dir, rel_path);
    struct stat st;
    return stat(full, &st) == 0;
}

static void save_slot_path(int slot, char *out, size_t out_sz) {
#ifdef PLATFORM_VITA
    ensure_dir("ux0:data/fearandhunger/save");
    snprintf(out, out_sz, "ux0:data/fearandhunger/save/file%d.sav", slot);
#else
    mkdir("save", 0755);
    snprintf(out, out_sz, "save/file%d.sav", slot);
#endif
}

bool rpg_save_write(int slot, const void *data, size_t size) {
    char path[256];
    save_slot_path(slot, path, sizeof(path));
    FILE *f = fopen(path, "wb");
    if (!f) { rpg_log_error("Failed to write save %s", path); return false; }
    bool ok = (fwrite(data, 1, size, f) == size);
    fclose(f);
    return ok;
}

uint8_t *rpg_save_read(int slot, size_t *out_size) {
    if (out_size) *out_size = 0;
    char path[256];
    save_slot_path(slot, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return NULL; }
    if (out_size) *out_size = (size_t)sz;
    return buf;
}

bool rpg_save_exists(int slot) {
    char path[256];
#ifdef PLATFORM_VITA
    snprintf(path, sizeof(path), "ux0:data/fearandhunger/save/file%d.sav", slot);
#else
    snprintf(path, sizeof(path), "save/file%d.sav", slot);
#endif
    struct stat st;
    return stat(path, &st) == 0;
}

uint8_t *rpg_read_asset(const char *rel_path, size_t *out_size) {
    if (out_size) *out_size = 0;
    const PakEntry *e = find_pak_entry(rel_path);
    if (e) {
        uint8_t *buf = (uint8_t *)malloc((size_t)e->size + 1);
        if (!buf) return NULL;
        if (e->size > 0) {
            if (fseeko(g_pak_file, (off_t)e->offset, SEEK_SET) != 0 ||
                fread(buf, 1, (size_t)e->size, g_pak_file) != (size_t)e->size) {
                free(buf);
                return NULL;
            }
        }
        buf[e->size] = '\0';
        if (out_size) *out_size = (size_t)e->size;
        return buf;
    }

    char full[768];
    snprintf(full, sizeof(full), "%s/%s", g_game_dir, rel_path);
    FILE *f = fopen(full, "rb");
    if (!f) return NULL;
    fseeko(f, 0, SEEK_END);
    off_t sz = ftello(f);
    fseeko(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return NULL;
    }
    buf[sz] = '\0';
    fclose(f);
    if (out_size) *out_size = (size_t)sz;
    return buf;
}

/* =========================================================================
 * Graphics, Texture Cache & GPU Font Atlas
 * ========================================================================= */
#define MAX_TEXTURES 256
#define MAX_VRAM_BYTES (48 * 1024 * 1024)
#define ATLAS_W 512
#define ATLAS_H 512
#define GLYPH_FIRST 32
#define GLYPH_COUNT 96

typedef struct {
    int x, y, w, h;
    int xoff, yoff;
    float advance;
} CachedGlyph;

static bool g_headless = false;
static SDL_Window *g_win = NULL;
static SDL_Renderer *g_ren = NULL;
static uint32_t g_frame = 0;
static RpgTexture g_tex_pool[MAX_TEXTURES];
static size_t g_vram_bytes = 0;

static SDL_Texture *g_font_tex = NULL;
static CachedGlyph g_glyphs[GLYPH_COUNT];
static float g_font_ascent = 20.0f;

#ifdef USE_LIBPNG
typedef struct { const uint8_t *data; size_t size; size_t pos; } PngReader;

static void png_read_fn(png_structp p, png_bytep out, png_size_t len) {
    PngReader *r = (PngReader *)png_get_io_ptr(p);
    if (r->pos + len > r->size) { png_error(p, "EOF"); return; }
    memcpy(out, r->data + r->pos, len);
    r->pos += len;
}

static uint8_t *decode_png_rgba(const uint8_t *data, size_t size, int *ow, int *oh) {
    if (size < 8 || png_sig_cmp(data, 0, 8) != 0) return NULL;
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) return NULL;
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_read_struct(&png, NULL, NULL); return NULL; }
    uint8_t *pixels = NULL;
    png_bytep *rows = NULL;
    if (setjmp(png_jmpbuf(png))) {
        free(rows); free(pixels);
        png_destroy_read_struct(&png, &info, NULL);
        return NULL;
    }
    PngReader rd = { data, size, 0 };
    png_set_read_fn(png, &rd, png_read_fn);
    png_read_info(png, info);

    png_uint_32 w = png_get_image_width(png, info);
    png_uint_32 h = png_get_image_height(png, info);
    png_byte ct = png_get_color_type(png, info);
    png_byte bd = png_get_bit_depth(png, info);

    if (bd == 16) png_set_strip_16(png);
    if (ct == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (ct == PNG_COLOR_TYPE_GRAY && bd < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (ct == PNG_COLOR_TYPE_RGB || ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_PALETTE)
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    if (ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png);
    png_read_update_info(png, info);

    pixels = (uint8_t *)malloc((size_t)w * (size_t)h * 4);
    rows = (png_bytep *)malloc((size_t)h * sizeof(png_bytep));
    if (!pixels || !rows) longjmp(png_jmpbuf(png), 1);
    for (png_uint_32 y = 0; y < h; ++y) rows[y] = pixels + (size_t)y * w * 4;
    png_read_image(png, rows);

    free(rows);
    png_destroy_read_struct(&png, &info, NULL);
    *ow = (int)w; *oh = (int)h;
    return pixels;
}
#endif

bool rpg_gfx_init(bool headless) {
    g_headless = headless;
    memset(g_tex_pool, 0, sizeof(g_tex_pool));
    g_vram_bytes = 0;
    g_frame = 0;

    if (g_headless) {
        rpg_log_info("GFX initialized (headless %dx%d)", RPG_SCREEN_W, RPG_SCREEN_H);
        return true;
    }

    if (SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) < 0) {
        rpg_log_error("SDL_InitSubSystem(VIDEO) failed: %s", SDL_GetError());
        return false;
    }

#ifdef PLATFORM_VITA
    int win_w = 960, win_h = 544;
    uint32_t flags = SDL_WINDOW_SHOWN;
#else
    int win_w = RPG_SCREEN_W, win_h = RPG_SCREEN_H;
    uint32_t flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
#endif

    g_win = SDL_CreateWindow("Fear & Hunger (RPG C Engine)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h, flags);
    if (!g_win) { rpg_log_error("SDL_CreateWindow failed: %s", SDL_GetError()); return false; }
    g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!g_ren) g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_SOFTWARE);
    if (!g_ren) { rpg_log_error("SDL_CreateRenderer failed: %s", SDL_GetError()); return false; }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_RenderSetLogicalSize(g_ren, RPG_SCREEN_W, RPG_SCREEN_H);
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);

    SDL_RendererInfo info;
    SDL_GetRendererInfo(g_ren, &info);
    rpg_log_info("GFX initialized (SDL2 driver=%s %dx%d -> %dx%d)",
                 info.name ? info.name : "?", win_w, win_h, RPG_SCREEN_W, RPG_SCREEN_H);
    return true;
}

void rpg_gfx_shutdown(void) {
    for (int i = 0; i < MAX_TEXTURES; ++i) {
        if (g_tex_pool[i].tex) SDL_DestroyTexture(g_tex_pool[i].tex);
    }
    memset(g_tex_pool, 0, sizeof(g_tex_pool));
    g_vram_bytes = 0;
    if (g_font_tex) { SDL_DestroyTexture(g_font_tex); g_font_tex = NULL; }
    if (g_ren) { SDL_DestroyRenderer(g_ren); g_ren = NULL; }
    if (g_win) { SDL_DestroyWindow(g_win); g_win = NULL; }
}

void rpg_gfx_begin_frame(void) {
    ++g_frame;
    if (g_ren) {
        SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
        SDL_RenderClear(g_ren);
    }
}

void rpg_gfx_end_frame(void) {
    if (g_ren) SDL_RenderPresent(g_ren);
}

static void evict_one_lru(void) {
    int oldest = -1;
    for (int i = 0; i < MAX_TEXTURES; ++i) {
        if (!g_tex_pool[i].key[0] || g_tex_pool[i].keep_resident) continue;
        if (oldest < 0 || g_tex_pool[i].last_frame < g_tex_pool[oldest].last_frame) oldest = i;
    }
    if (oldest >= 0) {
        if (g_tex_pool[oldest].tex) SDL_DestroyTexture(g_tex_pool[oldest].tex);
        g_vram_bytes -= g_tex_pool[oldest].bytes;
        memset(&g_tex_pool[oldest], 0, sizeof(RpgTexture));
    }
}

void rpg_gfx_evict_non_resident(void) {
    for (int i = 0; i < MAX_TEXTURES; ++i) {
        if (g_tex_pool[i].key[0] && !g_tex_pool[i].keep_resident) {
            if (g_tex_pool[i].tex) SDL_DestroyTexture(g_tex_pool[i].tex);
            g_vram_bytes -= g_tex_pool[i].bytes;
            memset(&g_tex_pool[i], 0, sizeof(RpgTexture));
        }
    }
}

RpgTexture *rpg_gfx_get_texture(const char *rel_path, bool keep_resident) {
    if (!rel_path || !rel_path[0]) return NULL;
    int free_slot = -1;
    for (int i = 0; i < MAX_TEXTURES; ++i) {
        if (g_tex_pool[i].key[0]) {
            if (strcmp(g_tex_pool[i].key, rel_path) == 0) {
                g_tex_pool[i].last_frame = g_frame;
                if (keep_resident) g_tex_pool[i].keep_resident = true;
                return &g_tex_pool[i];
            }
        } else if (free_slot < 0) {
            free_slot = i;
        }
    }
    if (free_slot < 0) {
        evict_one_lru();
        for (int i = 0; i < MAX_TEXTURES; ++i) {
            if (!g_tex_pool[i].key[0]) { free_slot = i; break; }
        }
        if (free_slot < 0) return NULL;
    }

    size_t fsize = 0;
    uint8_t *raw = rpg_read_asset(rel_path, &fsize);
    if (!raw) return NULL;

    int w = 0, h = 0;
    uint8_t *rgba = NULL;
#ifdef USE_LIBPNG
    rgba = decode_png_rgba(raw, fsize, &w, &h);
#endif
    if (!rgba) {
        int ch = 0;
        rgba = stbi_load_from_memory(raw, (int)fsize, &w, &h, &ch, 4);
    }
    free(raw);
    if (!rgba) return NULL;

    size_t bytes = (size_t)w * (size_t)h * 4;
    while (g_vram_bytes + bytes > MAX_VRAM_BYTES) {
        size_t before = g_vram_bytes;
        evict_one_lru();
        if (g_vram_bytes == before) break;
    }

    SDL_Texture *tex = NULL;
    if (g_ren) {
        tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
        if (tex) {
            SDL_UpdateTexture(tex, NULL, rgba, w * 4);
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        }
    }
    free(rgba);

    RpgTexture *slot = &g_tex_pool[free_slot];
    slot->tex = tex;
    slot->w = w;
    slot->h = h;
    slot->last_frame = g_frame;
    slot->bytes = bytes;
    slot->keep_resident = keep_resident;
    snprintf(slot->key, sizeof(slot->key), "%s", rel_path);
    g_vram_bytes += bytes;
    return slot;
}

void rpg_gfx_draw_tex(RpgTexture *t, int sx, int sy, int sw, int sh,
                      float dx, float dy, float dw, float dh, uint8_t alpha) {
    if (!g_ren || !t || !t->tex || alpha == 0 || sw <= 0 || sh <= 0) return;
    SDL_SetTextureBlendMode(t->tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(t->tex, alpha);
    SDL_Rect src = { sx, sy, sw, sh };
    SDL_FRect dst = { dx, dy, dw, dh };
    SDL_RenderCopyF(g_ren, t->tex, &src, &dst);
}

void rpg_gfx_draw_tex_blend(RpgTexture *t, int sx, int sy, int sw, int sh,
                            float dx, float dy, float dw, float dh, uint8_t alpha, int blend_mode) {
    if (!g_ren || !t || !t->tex || alpha == 0 || sw <= 0 || sh <= 0) return;
    SDL_BlendMode bm = SDL_BLENDMODE_BLEND;
    if (blend_mode == 1) bm = SDL_BLENDMODE_ADD;
    else if (blend_mode == 2) bm = SDL_BLENDMODE_MOD;
    SDL_SetTextureBlendMode(t->tex, bm);
    SDL_SetTextureAlphaMod(t->tex, alpha);
    SDL_Rect src = { sx, sy, sw, sh };
    SDL_FRect dst = { dx, dy, dw, dh };
    SDL_RenderCopyF(g_ren, t->tex, &src, &dst);
}

void rpg_gfx_draw_tex_opaque(RpgTexture *t, int sx, int sy, int sw, int sh,
                             float dx, float dy, float dw, float dh) {
    if (!g_ren || !t || !t->tex || sw <= 0 || sh <= 0) return;
    SDL_SetTextureBlendMode(t->tex, SDL_BLENDMODE_NONE);
    SDL_SetTextureAlphaMod(t->tex, 255);
    SDL_Rect src = { sx, sy, sw, sh };
    SDL_FRect dst = { dx, dy, dw, dh };
    SDL_RenderCopyF(g_ren, t->tex, &src, &dst);
}

void rpg_gfx_fill_rect(float x, float y, float w, float h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!g_ren || a == 0 || w <= 0 || h <= 0) return;
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(g_ren, r, g, b, a);
    SDL_FRect rc = { x, y, w, h };
    SDL_RenderFillRectF(g_ren, &rc);
}

bool rpg_gfx_load_font(const char *rel_path, float pixel_height) {
    size_t sz = 0;
    uint8_t *ttf = rpg_read_asset(rel_path, &sz);
    if (!ttf) { rpg_log_error("Failed to load font: %s", rel_path); return false; }

    stbtt_fontinfo font;
    if (!stbtt_InitFont(&font, ttf, stbtt_GetFontOffsetForIndex(ttf, 0))) { free(ttf); return false; }

    float scale = stbtt_ScaleForPixelHeight(&font, pixel_height);
    int asc = 0, desc = 0, lg = 0;
    stbtt_GetFontVMetrics(&font, &asc, &desc, &lg);
    g_font_ascent = (float)asc * scale;

    uint8_t *atlas = (uint8_t *)calloc(ATLAS_W * ATLAS_H * 4, 1);
    if (!atlas) { free(ttf); return false; }

    int pen_x = 2, pen_y = 2, row_h = 0;
    for (int i = 0; i < GLYPH_COUNT; ++i) {
        int cp = GLYPH_FIRST + i;
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font, cp, &adv, &lsb);
        g_glyphs[i].advance = (float)adv * scale;

        int gw = 0, gh = 0, xoff = 0, yoff = 0;
        unsigned char *bmp = stbtt_GetCodepointBitmap(&font, scale, scale, cp, &gw, &gh, &xoff, &yoff);
        if (!bmp || gw <= 0 || gh <= 0) {
            if (bmp) stbtt_FreeBitmap(bmp, NULL);
            g_glyphs[i].w = 0; g_glyphs[i].h = 0;
            continue;
        }
        int pw = gw + 4, ph = gh + 4;
        if (pen_x + pw >= ATLAS_W) { pen_x = 2; pen_y += row_h + 2; row_h = 0; }
        if (pen_y + ph >= ATLAS_H) { stbtt_FreeBitmap(bmp, NULL); break; }

        for (int gy = 0; gy < gh; ++gy) {
            for (int gx = 0; gx < gw; ++gx) {
                uint8_t cov = bmp[gy * gw + gx];
                if (!cov) continue;
                for (int oy = -1; oy <= 1; ++oy) {
                    for (int ox = -1; ox <= 1; ++ox) {
                        uint8_t *p = &atlas[((pen_y + 2 + gy + oy) * ATLAS_W + (pen_x + 2 + gx + ox)) * 4];
                        if (cov > p[3]) { p[0] = 0; p[1] = 0; p[2] = 0; p[3] = cov; }
                    }
                }
            }
        }
        for (int gy = 0; gy < gh; ++gy) {
            for (int gx = 0; gx < gw; ++gx) {
                uint8_t cov = bmp[gy * gw + gx];
                if (!cov) continue;
                uint8_t *p = &atlas[((pen_y + 2 + gy) * ATLAS_W + (pen_x + 2 + gx)) * 4];
                p[0] = cov; p[1] = cov; p[2] = cov;
                if (cov > p[3]) p[3] = cov;
            }
        }
        g_glyphs[i] = (CachedGlyph){ pen_x, pen_y, pw, ph, xoff - 2, yoff - 2, g_glyphs[i].advance };
        pen_x += pw + 1;
        if (ph > row_h) row_h = ph;
        stbtt_FreeBitmap(bmp, NULL);
    }

    if (g_ren) {
        if (g_font_tex) SDL_DestroyTexture(g_font_tex);
        g_font_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, ATLAS_W, ATLAS_H);
        if (g_font_tex) {
            SDL_UpdateTexture(g_font_tex, NULL, atlas, ATLAS_W * 4);
            SDL_SetTextureBlendMode(g_font_tex, SDL_BLENDMODE_BLEND);
        }
    }
    free(atlas); free(ttf);
    rpg_log_info("Baked GPU font atlas (%s, %.0fpx)", rel_path, pixel_height);
    return true;
}

float rpg_gfx_measure_text(const char *utf8) {
    if (!utf8) return 0.0f;
    float w = 0.0f;
    for (const unsigned char *p = (const unsigned char *)utf8; *p; ++p) {
        int idx = (*p >= GLYPH_FIRST && *p < GLYPH_FIRST + GLYPH_COUNT) ? (*p - GLYPH_FIRST) : 0;
        w += g_glyphs[idx].advance;
    }
    return w;
}

void rpg_gfx_draw_text(const char *utf8, float x, float y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!g_ren || !g_font_tex || !utf8 || !utf8[0] || a == 0) return;
    SDL_SetTextureColorMod(g_font_tex, r, g, b);
    SDL_SetTextureAlphaMod(g_font_tex, a);
    float pen_x = x, base_y = y + g_font_ascent;
    for (const unsigned char *p = (const unsigned char *)utf8; *p; ++p) {
        if (*p < GLYPH_FIRST || *p >= GLYPH_FIRST + GLYPH_COUNT) continue;
        const CachedGlyph *gl = &g_glyphs[*p - GLYPH_FIRST];
        if (gl->w > 0 && gl->h > 0) {
            SDL_Rect src = { gl->x, gl->y, gl->w, gl->h };
            SDL_FRect dst = { pen_x + (float)gl->xoff, base_y + (float)gl->yoff, (float)gl->w, (float)gl->h };
            SDL_RenderCopyF(g_ren, g_font_tex, &src, &dst);
        }
        pen_x += gl->advance;
    }
}

void rpg_gfx_draw_text_aligned(const char *utf8, float x, float y, float max_w, int align,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    float tw = rpg_gfx_measure_text(utf8);
    float dx = x;
    if (align == 1) dx = x + (max_w - tw) * 0.5f;
    else if (align == 2) dx = x + (max_w - tw);
    rpg_gfx_draw_text(utf8, dx, y, r, g, b, a);
}

void rpg_gfx_draw_window(float x, float y, float w, float h, uint8_t opacity) {
    if (!g_ren || w <= 8 || h <= 8) return;
    RpgTexture *ws = rpg_gfx_get_texture("img/system/Window.png", true);
    if (!ws || !ws->tex) { rpg_gfx_fill_rect(x, y, w, h, 12, 12, 18, opacity); return; }
    rpg_gfx_draw_tex(ws, 0, 0, 96, 96, x + 4, y + 4, w - 8, h - 8, opacity);
    int m = 24;
    rpg_gfx_draw_tex(ws, 96,      0,  m, m, x,         y,         (float)m, (float)m, 255);
    rpg_gfx_draw_tex(ws, 96 + 72, 0,  m, m, x + w - m, y,         (float)m, (float)m, 255);
    rpg_gfx_draw_tex(ws, 96,      72, m, m, x,         y + h - m, (float)m, (float)m, 255);
    rpg_gfx_draw_tex(ws, 96 + 72, 72, m, m, x + w - m, y + h - m, (float)m, (float)m, 255);
    if (w > m * 2) {
        rpg_gfx_draw_tex(ws, 96 + m, 0,  48, m, x + m, y,         w - m * 2, (float)m, 255);
        rpg_gfx_draw_tex(ws, 96 + m, 72, 48, m, x + m, y + h - m, w - m * 2, (float)m, 255);
    }
    if (h > m * 2) {
        rpg_gfx_draw_tex(ws, 96,      m, m, 48, x,         y + m, (float)m, h - m * 2, 255);
        rpg_gfx_draw_tex(ws, 96 + 72, m, m, 48, x + w - m, y + m, (float)m, h - m * 2, 255);
    }
}

void rpg_gfx_draw_cursor(float x, float y, float w, float h, uint8_t alpha) {
    RpgTexture *ws = rpg_gfx_get_texture("img/system/Window.png", true);
    if (ws && ws->tex) rpg_gfx_draw_tex(ws, 96, 96, 48, 48, x, y, w, h, alpha);
    else rpg_gfx_fill_rect(x, y, w, h, 180, 140, 140, alpha);
}

void rpg_gfx_draw_icon(int icon_index, float x, float y) {
    if (icon_index <= 0) return;
    RpgTexture *ic = rpg_gfx_get_texture("img/system/IconSet.png", true);
    if (!ic || !ic->tex) return;
    rpg_gfx_draw_tex(ic, (icon_index % 16) * 32, (icon_index / 16) * 32, 32, 32, x, y, 32, 32, 255);
}
