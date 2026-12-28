/*
 * Rasterizes a TrueType font into a signed distance field atlas with FreeType,
 * loaded at run time so that nothing but the headers is needed to build.
 * ASCII 32..126 and the middle dot fill a 16x6 grid of 72x72 RGBA8 cells; the
 * distance is in the alpha channel, with 0.5 on the glyph edge. Taken from the
 * Bloody engine (MIT), which dropped its runtime rasterizer.
 */
#include <dlfcn.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <ft2build.h>
#include FT_FREETYPE_H

enum {
    COLS = 16,
    ROWS = 6,
    SLOTS = COLS * ROWS,
    CELL = 72,
    ORIGIN_X = 12,
    BASELINE_Y = 52
};

typedef FT_Error (*InitFn)(FT_Library *);
typedef FT_Error (*NewFaceFn)(FT_Library, const char *, FT_Long, FT_Face *);
typedef FT_Error (*SetPixelSizesFn)(FT_Face, FT_UInt, FT_UInt);
typedef FT_Error (*LoadCharFn)(FT_Face, FT_ULong, FT_Int32);
typedef FT_Error (*DoneFn)(FT_Library);

static void distance_field(float fg[CELL][CELL], int spread, uint8_t *cell, size_t stride) {
    float scale = 1.0f / (2.0f * (float)spread);
    for (int y = 0; y < CELL; ++y) {
        uint8_t *dst = cell + (size_t)y * stride;
        for (int x = 0; x < CELL; ++x) {
            float fa = fg[y][x];
            int inside = fa >= 0.5f;
            int min_d2 = spread * spread;
            int y_min = y - spread < 0 ? 0 : y - spread;
            int y_max = y + spread >= CELL ? CELL - 1 : y + spread;
            int x_min = x - spread < 0 ? 0 : x - spread;
            int x_max = x + spread >= CELL ? CELL - 1 : x + spread;
            for (int sy = y_min; sy <= y_max; ++sy) {
                int dy2 = (y - sy) * (y - sy);
                if (dy2 >= min_d2) continue;
                for (int sx = x_min; sx <= x_max; ++sx) {
                    if ((fg[sy][sx] >= 0.5f) == inside) continue;
                    int d2 = (x - sx) * (x - sx) + dy2;
                    if (d2 < min_d2) min_d2 = d2;
                }
            }
            /* Edge pixels take their distance from the anti-aliasing. */
            float dist = sqrtf((float)min_d2);
            float signed_d = min_d2 <= 1 ? fa - 0.5f : inside ? dist : -dist;
            float v = (0.5f + signed_d * scale) * 255.0f;
            dst[x * 4 + 0] = 255u;
            dst[x * 4 + 1] = 255u;
            dst[x * 4 + 2] = 255u;
            dst[x * 4 + 3] = v <= 0.0f ? 0u : v >= 255.0f ? 255u : (uint8_t)(v + 0.5f);
        }
    }
}

/* Fills a 1152x432 atlas and 96 advances, in ems. Returns 0 on failure. */
uint32_t wsf_raster_sdf(const uint8_t *path, size_t path_len, uint32_t pixel_size, uint32_t spread,
                        uint8_t *rgba, size_t rgba_len, float *advances, size_t advances_len) {
    char name[4096];
    if (path_len == 0u || path_len >= sizeof(name)) return 0u;
    if (pixel_size == 0u || spread == 0u || spread > 16u) return 0u;
    if (rgba_len != (size_t)(COLS * CELL) * (ROWS * CELL) * 4u || advances_len != SLOTS) return 0u;
    memcpy(name, path, path_len);
    name[path_len] = '\0';

    void *so = dlopen("libfreetype.so.6", RTLD_LAZY);
    if (!so) so = dlopen("libfreetype.so", RTLD_LAZY);
    if (!so) so = dlopen("libfreetype.6.dylib", RTLD_LAZY);
    if (!so) so = dlopen("/opt/homebrew/opt/freetype/lib/libfreetype.dylib", RTLD_LAZY);
    if (!so) return 0u;
    InitFn init = (InitFn)dlsym(so, "FT_Init_FreeType");
    NewFaceFn new_face = (NewFaceFn)dlsym(so, "FT_New_Face");
    SetPixelSizesFn set_pixel_sizes = (SetPixelSizesFn)dlsym(so, "FT_Set_Pixel_Sizes");
    LoadCharFn load_char = (LoadCharFn)dlsym(so, "FT_Load_Char");
    DoneFn done = (DoneFn)dlsym(so, "FT_Done_FreeType");
    if (!init || !new_face || !set_pixel_sizes || !load_char || !done) return 0u;

    FT_Library lib = NULL;
    FT_Face face = NULL;
    if (init(&lib) != 0) return 0u;
    if (new_face(lib, name, 0, &face) != 0 || set_pixel_sizes(face, 0u, pixel_size) != 0) {
        done(lib);
        return 0u;
    }

    size_t stride = (size_t)(COLS * CELL) * 4u;
    float fg[CELL][CELL];
    for (int slot = 0; slot < SLOTS; ++slot) {
        memset(fg, 0, sizeof(fg));
        advances[slot] = 0.5f;
        if (load_char(face, slot < 95 ? (FT_ULong)(32 + slot) : 0x00B7u, FT_LOAD_RENDER) == 0) {
            FT_GlyphSlot g = face->glyph;
            advances[slot] = ((float)g->advance.x / 64.0f) * (1.0f / (float)pixel_size);
            int left = ORIGIN_X + g->bitmap_left;
            int top = BASELINE_Y - g->bitmap_top;
            int pitch = g->bitmap.pitch;
            for (int by = 0; by < (int)g->bitmap.rows; ++by) {
                int y = top + by;
                if (y < 2 || y >= CELL - 2) continue;
                const uint8_t *row = pitch >= 0
                    ? g->bitmap.buffer + by * pitch
                    : g->bitmap.buffer + ((int)g->bitmap.rows - 1 - by) * -pitch;
                for (int bx = 0; bx < (int)g->bitmap.width; ++bx) {
                    int x = left + bx;
                    if (x >= 2 && x < CELL - 2) fg[y][x] = (float)row[bx] / 255.0f;
                }
            }
        }
        uint8_t *cell = rgba + (size_t)(slot / COLS) * CELL * stride + (size_t)(slot % COLS) * CELL * 4u;
        distance_field(fg, (int)spread, cell, stride);
    }
    done(lib);
    return 1u;
}
