/*
 * Native SF2 PS4 boot loading screen (100% BYOD-clean).
 *
 * At startup, loads user-extracted SF2 splash assets (startLoading_left +
 * startLoading_right + loading_circle + TopPanel.Level_bar_Empty +
 * TopPanel.Level_bar + majallab.ttf) from /data/sf2/boot_splash/splash.bin
 * (generated from the user's own romfs.img via tools/gen_boot_splash.py).
 * If splash.bin is not present, falls back cleanly to a self-contained
 * procedural loading screen with the same live progress bar and spinner.
 *
 * Renders at 960x540 @ ~10 Hz (~20 MB/s) with a live monotonic progress bar
 * driven by real boot stages + RomFS I/O + smooth XML-stall progression, and
 * frees all buffers automatically once Unity renders live frames.
 */
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_THREAD_LOCALS
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

#include "platform.h"

#define SF2_SPLASH_MAGIC      "SF2S"
#define SF2_SPLASH_VERSION    1u
#define SF2_SPLASH_MAX_FILE   (4u << 20)
#define SF2_SPLASH_MAX_GLYPHS 16u

typedef struct __attribute__((packed)) {
    char     magic[4];
    uint32_t version;
    uint32_t w;
    uint32_t h;
    uint32_t spin_x;
    uint32_t spin_y;
    uint32_t spin_sz;
    uint32_t bar_x;
    uint32_t bar_y;
    uint32_t bar_w;
    uint32_t bar_h;
    uint32_t pct_x;
    uint32_t pct_y;
    uint32_t pct_max_w;
    uint32_t glyph_cell_w;
    uint32_t glyph_cell_h;
    uint32_t glyph_count;
    uint8_t  glyph_adv[SF2_SPLASH_MAX_GLYPHS];
    uint32_t bg_len;
    uint32_t spin_len;
    uint32_t bar_len;
    uint32_t digits_len;
} Sf2SplashPackHeader;

_Static_assert(sizeof(Sf2SplashPackHeader) == 100, "Sf2SplashPackHeader must match Python pack layout");

typedef struct {
    uint32_t w, h;
    uint32_t spin_x, spin_y, spin_sz;
    uint32_t bar_x, bar_y, bar_w, bar_h;
    uint32_t pct_x, pct_y, pct_max_w;
    uint32_t glyph_cell_w, glyph_cell_h, glyph_count;
    uint8_t  glyph_adv[SF2_SPLASH_MAX_GLYPHS];
} SplashLayout;

static pthread_mutex_t g_splash_mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic bool g_splash_active = true;
static _Atomic bool g_splash_freed = false;
static _Atomic uint32_t g_boot_stage_permille = 40u;
static _Atomic uint64_t g_boot_io_bytes = 0u;

static SplashLayout g_lay;
static uint8_t *g_bg_clean;
static uint8_t *g_frame_rgba;
static uint8_t *g_spin_rgba;
static uint8_t *g_bar_rgba;
static uint8_t *g_digits_rgba;
static int g_dig_w, g_dig_h;
static uint64_t g_boot_t0_ns;
static uint64_t g_last_anim_ns;
static uint64_t g_last_live_ns;
static uint32_t g_shown_permille;
static unsigned g_live_streak;
static bool g_decoded;
static bool g_decode_failed;

bool ps4_boot_splash_active(void) {
    return atomic_load_explicit(&g_splash_active, memory_order_acquire);
}

void ps4_boot_splash_set_stage(uint32_t min_permille) {
    if (min_permille > 1000u) min_permille = 1000u;
    uint32_t cur = atomic_load_explicit(&g_boot_stage_permille, memory_order_relaxed);
    while (min_permille > cur) {
        if (atomic_compare_exchange_weak_explicit(&g_boot_stage_permille, &cur, min_permille,
                                                  memory_order_release, memory_order_relaxed)) {
            break;
        }
    }
}

void ps4_boot_splash_note_io(size_t bytes) {
    if (!bytes) return;
    if (!atomic_load_explicit(&g_splash_active, memory_order_relaxed)) return;
    atomic_fetch_add_explicit(&g_boot_io_bytes, (uint64_t)bytes, memory_order_relaxed);
}

void ps4_boot_splash_note_game_frame(uint64_t frame, uint64_t total_draws) {
    if (!atomic_load_explicit(&g_splash_active, memory_order_relaxed)) return;
    /* Wait until Unity has issued real draw calls past initial clear frames and
       is presenting continuously (post ~32s XML stall). */
    if (frame < 10 || total_draws == 0) {
        g_live_streak = 0;
        return;
    }
    ps4_boot_splash_set_stage(1000u);
    uint64_t now = plat_now_ns();
    if (g_last_live_ns && (now - g_last_live_ns) < 400000000ULL) {
        g_live_streak++;
    } else {
        g_live_streak = 1;
    }
    g_last_live_ns = now;
    if (g_live_streak >= 4) {
        atomic_store_explicit(&g_splash_active, false, memory_order_release);
        fprintf(stderr, "[ps4] boot splash dismissed on live frame %llu (draws=%llu)\n",
                (unsigned long long)frame, (unsigned long long)total_draws);
    }
}

static void free_decoded_locked(void) {
    free(g_bg_clean);    g_bg_clean = NULL;
    free(g_frame_rgba);  g_frame_rgba = NULL;
    free(g_spin_rgba);   g_spin_rgba = NULL;
    free(g_bar_rgba);    g_bar_rgba = NULL;
    free(g_digits_rgba); g_digits_rgba = NULL;
    g_decoded = false;
}

static inline void blend_pixel(uint8_t *d, uint8_t sr, uint8_t sg, uint8_t sb, uint32_t sa) {
    if (sa == 0u) return;
    if (sa >= 255u) {
        d[0] = sr; d[1] = sg; d[2] = sb; d[3] = 255u;
        return;
    }
    uint32_t inv = 255u - sa;
    d[0] = (uint8_t)((sr * sa + d[0] * inv + 127u) / 255u);
    d[1] = (uint8_t)((sg * sa + d[1] * inv + 127u) / 255u);
    d[2] = (uint8_t)((sb * sa + d[2] * inv + 127u) / 255u);
    d[3] = 255u;
}

/* ---- Minimal 5x7 bitmap font for clean procedural fallback (zero game assets) ---- */
static const uint8_t *glyph5x7(char c) {
    static const uint8_t k_space[7] = {0x00,0x00,0x00,0x00,0x00,0x00,0x00};
    static const uint8_t k_dot[7]   = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
    static const uint8_t k_pct[7]   = {0x19,0x19,0x02,0x04,0x08,0x13,0x13};
    static const uint8_t k_dig[10][7] = {
        {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
        {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
        {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* 2 */
        {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}, /* 3 */
        {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
        {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
        {0x0E,0x10,0x1E,0x11,0x11,0x11,0x0E}, /* 6 */
        {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
        {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
        {0x0E,0x11,0x11,0x0F,0x01,0x01,0x0E}, /* 9 */
    };
    static const uint8_t k_A[7] = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11};
    static const uint8_t k_D[7] = {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E};
    static const uint8_t k_F[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10};
    static const uint8_t k_G[7] = {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F};
    static const uint8_t k_H[7] = {0x11,0x11,0x11,0x1F,0x11,0x11,0x11};
    static const uint8_t k_I[7] = {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E};
    static const uint8_t k_L[7] = {0x10,0x10,0x10,0x10,0x10,0x10,0x1F};
    static const uint8_t k_N[7] = {0x11,0x19,0x15,0x13,0x11,0x11,0x11};
    static const uint8_t k_O[7] = {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E};
    static const uint8_t k_S[7] = {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E};
    static const uint8_t k_T[7] = {0x1F,0x04,0x04,0x04,0x04,0x04,0x04};
    static const uint8_t k_W[7] = {0x11,0x11,0x11,0x15,0x15,0x1B,0x11};
    if (c >= '0' && c <= '9') return k_dig[c - '0'];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    switch (c) {
    case '.': return k_dot;
    case '%': return k_pct;
    case 'A': return k_A; case 'D': return k_D; case 'F': return k_F;
    case 'G': return k_G; case 'H': return k_H; case 'I': return k_I;
    case 'L': return k_L; case 'N': return k_N; case 'O': return k_O;
    case 'S': return k_S; case 'T': return k_T; case 'W': return k_W;
    default:  return k_space;
    }
}

static void draw_text_5x7(uint8_t *buf, int bw, int bh, int x0, int y0, int scale,
                          const char *txt, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    int cx = x0;
    for (const char *p = txt; *p; ++p) {
        const uint8_t *bm = glyph5x7(*p);
        for (int row = 0; row < 7; ++row) {
            uint8_t bits = bm[row];
            for (int col = 0; col < 5; ++col) {
                if (!(bits & (1u << (4 - col)))) continue;
                for (int sy = 0; sy < scale; ++sy) {
                    int py = y0 + row * scale + sy;
                    if (py < 0 || py >= bh) continue;
                    for (int sx = 0; sx < scale; ++sx) {
                        int px = cx + col * scale + sx;
                        if (px < 0 || px >= bw) continue;
                        uint8_t *d = buf + ((size_t)py * (size_t)bw + (size_t)px) * 4u;
                        blend_pixel(d, r, g, b, a);
                    }
                }
            }
        }
        cx += 6 * scale;
    }
}

static bool load_splash_pack_locked(void) {
    const char *root = getenv("SF2RECOMP_DATA_ROOT");
    if (!root || !root[0]) root = "/data/sf2";
    char path[512];
    snprintf(path, sizeof path, "%s/boot_splash/splash.bin", root);

    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;

    off_t end = lseek(fd, 0, SEEK_END);
    if (end <= (off_t)sizeof(Sf2SplashPackHeader) || end > (off_t)SF2_SPLASH_MAX_FILE) {
        close(fd);
        return false;
    }
    lseek(fd, 0, SEEK_SET);

    size_t fsz = (size_t)end;
    uint8_t *raw = (uint8_t *)malloc(fsz);
    if (!raw) { close(fd); return false; }

    size_t got = 0;
    while (got < fsz) {
        ssize_t r = read(fd, raw + got, fsz - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (got != fsz) { free(raw); return false; }

    Sf2SplashPackHeader hdr;
    memcpy(&hdr, raw, sizeof hdr);
    if (memcmp(hdr.magic, SF2_SPLASH_MAGIC, 4) != 0 || hdr.version != SF2_SPLASH_VERSION) {
        free(raw);
        return false;
    }
    if (hdr.w < 64u || hdr.w > 1920u || hdr.h < 64u || hdr.h > 1080u ||
        hdr.spin_sz < 8u || hdr.spin_sz > 256u ||
        hdr.bar_w < 16u || hdr.bar_w > hdr.w || hdr.bar_h < 4u || hdr.bar_h > 128u ||
        hdr.glyph_count < 11u || hdr.glyph_count > SF2_SPLASH_MAX_GLYPHS ||
        hdr.glyph_cell_w < 4u || hdr.glyph_cell_h < 4u ||
        hdr.spin_x + hdr.spin_sz > hdr.w || hdr.spin_y + hdr.spin_sz > hdr.h ||
        hdr.bar_x + hdr.bar_w > hdr.w || hdr.bar_y + hdr.bar_h > hdr.h) {
        free(raw);
        return false;
    }

    uint64_t total = (uint64_t)sizeof(Sf2SplashPackHeader) +
                     (uint64_t)hdr.bg_len + (uint64_t)hdr.spin_len +
                     (uint64_t)hdr.bar_len + (uint64_t)hdr.digits_len;
    if (total != (uint64_t)fsz) { free(raw); return false; }

    const uint8_t *p = raw + sizeof(Sf2SplashPackHeader);
    int bw = 0, bh = 0, sw = 0, sh = 0, fw = 0, fh = 0, ch = 0;
    g_bg_clean    = stbi_load_from_memory(p, (int)hdr.bg_len, &bw, &bh, &ch, 4);     p += hdr.bg_len;
    g_spin_rgba   = stbi_load_from_memory(p, (int)hdr.spin_len, &sw, &sh, &ch, 4);   p += hdr.spin_len;
    g_bar_rgba    = stbi_load_from_memory(p, (int)hdr.bar_len, &fw, &fh, &ch, 4);    p += hdr.bar_len;
    g_digits_rgba = stbi_load_from_memory(p, (int)hdr.digits_len, &g_dig_w, &g_dig_h, &ch, 4);
    free(raw);

    if (!g_bg_clean || !g_spin_rgba || !g_bar_rgba || !g_digits_rgba ||
        bw != (int)hdr.w || bh != (int)hdr.h ||
        sw != (int)hdr.spin_sz || sh != (int)hdr.spin_sz ||
        fw != (int)hdr.bar_w || fh != (int)hdr.bar_h ||
        g_dig_w != (int)(hdr.glyph_cell_w * hdr.glyph_count) ||
        g_dig_h != (int)hdr.glyph_cell_h) {
        free_decoded_locked();
        return false;
    }

    g_lay.w = hdr.w; g_lay.h = hdr.h;
    g_lay.spin_x = hdr.spin_x; g_lay.spin_y = hdr.spin_y; g_lay.spin_sz = hdr.spin_sz;
    g_lay.bar_x = hdr.bar_x; g_lay.bar_y = hdr.bar_y; g_lay.bar_w = hdr.bar_w; g_lay.bar_h = hdr.bar_h;
    g_lay.pct_x = hdr.pct_x; g_lay.pct_y = hdr.pct_y; g_lay.pct_max_w = hdr.pct_max_w;
    g_lay.glyph_cell_w = hdr.glyph_cell_w; g_lay.glyph_cell_h = hdr.glyph_cell_h;
    g_lay.glyph_count = hdr.glyph_count;
    memcpy(g_lay.glyph_adv, hdr.glyph_adv, sizeof g_lay.glyph_adv);
    fprintf(stderr, "[ps4] boot splash loaded from %s (%ux%u)\n", path, g_lay.w, g_lay.h);
    return true;
}

static bool build_procedural_fallback_locked(void) {
    const uint32_t W = 960u, H = 540u;
    const uint32_t SPIN_SZ = 32u;
    const uint32_t BAR_W = 424u, BAR_H = 18u;
    const uint32_t BAR_X = (W - BAR_W) / 2u, BAR_Y = 472u;
    const uint32_t CELL_W = 14u, CELL_H = 18u, GLYPHS = 11u;

    g_lay.w = W; g_lay.h = H;
    g_lay.spin_sz = SPIN_SZ;
    g_lay.spin_x = 392u; g_lay.spin_y = 422u;
    g_lay.bar_x = BAR_X; g_lay.bar_y = BAR_Y; g_lay.bar_w = BAR_W; g_lay.bar_h = BAR_H;
    g_lay.pct_x = BAR_X + BAR_W + 14u; g_lay.pct_y = BAR_Y; g_lay.pct_max_w = 56u;
    g_lay.glyph_cell_w = CELL_W; g_lay.glyph_cell_h = CELL_H; g_lay.glyph_count = GLYPHS;
    for (uint32_t i = 0; i < GLYPHS; ++i) g_lay.glyph_adv[i] = (i == 10u) ? 13u : 12u;

    g_bg_clean = (uint8_t *)malloc((size_t)W * H * 4u);
    g_spin_rgba = (uint8_t *)calloc((size_t)SPIN_SZ * SPIN_SZ * 4u, 1u);
    g_bar_rgba = (uint8_t *)malloc((size_t)BAR_W * BAR_H * 4u);
    g_dig_w = (int)(CELL_W * GLYPHS);
    g_dig_h = (int)CELL_H;
    g_digits_rgba = (uint8_t *)calloc((size_t)g_dig_w * (size_t)g_dig_h * 4u, 1u);
    if (!g_bg_clean || !g_spin_rgba || !g_bar_rgba || !g_digits_rgba) {
        free_decoded_locked();
        return false;
    }

    /* 1. Warm charcoal radial vignette background */
    for (uint32_t y = 0; y < H; ++y) {
        float ny = ((float)y - (float)H * 0.45f) / ((float)H * 0.65f);
        for (uint32_t x = 0; x < W; ++x) {
            float nx = ((float)x - (float)W * 0.5f) / ((float)W * 0.55f);
            float d = sqrtf(nx * nx + ny * ny);
            float v = 1.0f - (d > 1.25f ? 1.25f : d) * 0.62f;
            if (v < 0.14f) v = 0.14f;
            uint8_t *p = g_bg_clean + ((size_t)y * W + x) * 4u;
            p[0] = (uint8_t)(46.0f * v);
            p[1] = (uint8_t)(34.0f * v);
            p[2] = (uint8_t)(26.0f * v);
            p[3] = 255u;
        }
    }

    /* Subtle crimson emblem divider & clean title text */
    const char *title = "SHADOW FIGHT 2";
    int tw = (int)strlen(title) * 6 * 5 - 5;
    int tx = ((int)W - tw) / 2;
    draw_text_5x7(g_bg_clean, (int)W, (int)H, tx + 3, 208 + 3, 5, title, 8, 5, 4, 220);
    draw_text_5x7(g_bg_clean, (int)W, (int)H, tx,     208,     5, title, 240, 222, 186, 255);
    for (uint32_t y = 264; y < 268; ++y) {
        for (uint32_t x = W / 2 - 140; x < W / 2 + 140; ++x) {
            float edge = 1.0f - fabsf((float)x - (float)W * 0.5f) / 140.0f;
            uint8_t *p = g_bg_clean + ((size_t)y * W + x) * 4u;
            blend_pixel(p, 198, 48, 36, (uint32_t)(edge * 220.0f));
        }
    }

    /* "LOADING..." next to spinner */
    draw_text_5x7(g_bg_clean, (int)W, (int)H, (int)(g_lay.spin_x + SPIN_SZ + 14) + 2, 430 + 2, 2, "LOADING...", 8, 5, 4, 220);
    draw_text_5x7(g_bg_clean, (int)W, (int)H, (int)(g_lay.spin_x + SPIN_SZ + 14),     430,     2, "LOADING...", 242, 228, 198, 255);

    /* Progress bar track border & recess */
    for (int y = (int)BAR_Y - 3; y < (int)(BAR_Y + BAR_H) + 3; ++y) {
        for (int x = (int)BAR_X - 3; x < (int)(BAR_X + BAR_W) + 3; ++x) {
            bool border = (x < (int)BAR_X || x >= (int)(BAR_X + BAR_W) ||
                           y < (int)BAR_Y || y >= (int)(BAR_Y + BAR_H));
            uint8_t *p = g_bg_clean + ((size_t)y * W + (size_t)x) * 4u;
            if (border) blend_pixel(p, 138, 108, 76, 220);
            else        blend_pixel(p, 24, 16, 12, 235);
        }
    }

    /* 2. Segmented radial spinner (32x32) */
    const float half = (float)(SPIN_SZ - 1) * 0.5f;
    for (uint32_t y = 0; y < SPIN_SZ; ++y) {
        float dy = (float)y - half;
        for (uint32_t x = 0; x < SPIN_SZ; ++x) {
            float dx = (float)x - half;
            float r = sqrtf(dx * dx + dy * dy);
            if (r < 7.5f || r > 14.2f) continue;
            float ang = atan2f(dy, dx);
            if (ang < 0.0f) ang += 6.2831853f;
            float seg = ang / (6.2831853f / 12.0f);
            float frac = seg - floorf(seg);
            if (frac < 0.22f || frac > 0.78f) continue;
            float fade = 0.22f + 0.78f * (floorf(seg) / 11.0f);
            uint8_t *p = g_spin_rgba + ((size_t)y * SPIN_SZ + x) * 4u;
            p[0] = 246; p[1] = 228; p[2] = 194;
            p[3] = (uint8_t)(fade * 255.0f);
        }
    }

    /* 3. Gold-ember gradient fill bar */
    for (uint32_t y = 0; y < BAR_H; ++y) {
        float vy = 1.0f - fabsf(((float)y / (float)(BAR_H - 1)) - 0.35f) * 0.65f;
        for (uint32_t x = 0; x < BAR_W; ++x) {
            float t = (float)x / (float)(BAR_W - 1);
            uint8_t *p = g_bar_rgba + ((size_t)y * BAR_W + x) * 4u;
            p[0] = (uint8_t)((244.0f - 18.0f * t) * vy);
            p[1] = (uint8_t)((198.0f - 96.0f * t) * vy);
            p[2] = (uint8_t)((126.0f - 88.0f * t) * vy);
            p[3] = 255u;
        }
    }

    /* 4. Crisp 0..9% digit strip (scale 2x, 14x18 cells) */
    const char *glyphs = "0123456789%";
    for (uint32_t i = 0; i < GLYPHS; ++i) {
        char s[2] = { glyphs[i], '\0' };
        int gx = (int)(i * CELL_W) + 1;
        draw_text_5x7(g_digits_rgba, g_dig_w, g_dig_h, gx + 1, 2 + 1, 2, s, 8, 5, 4, 220);
        draw_text_5x7(g_digits_rgba, g_dig_w, g_dig_h, gx,     2,     2, s, 246, 232, 202, 255);
    }

    fprintf(stderr, "[ps4] boot splash using clean procedural fallback (%ux%u)\n", W, H);
    return true;
}

static bool splash_decode_locked(void) {
    if (g_decoded) return true;
    if (g_decode_failed) return false;

    if (!load_splash_pack_locked() && !build_procedural_fallback_locked()) {
        g_decode_failed = true;
        atomic_store_explicit(&g_splash_active, false, memory_order_release);
        return false;
    }

    size_t sz = (size_t)g_lay.w * (size_t)g_lay.h * 4u;
    g_frame_rgba = (uint8_t *)malloc(sz);
    if (!g_frame_rgba) {
        free_decoded_locked();
        g_decode_failed = true;
        atomic_store_explicit(&g_splash_active, false, memory_order_release);
        return false;
    }
    memcpy(g_frame_rgba, g_bg_clean, sz);
    g_boot_t0_ns = plat_now_ns();
    g_shown_permille = 0u;
    g_decoded = true;
    return true;
}

static inline void restore_rect_locked(int rx, int ry, int rw, int rh) {
    const int W = (int)g_lay.w;
    const int H = (int)g_lay.h;
    if (rx < 0) { rw += rx; rx = 0; }
    if (ry < 0) { rh += ry; ry = 0; }
    if (rx + rw > W) rw = W - rx;
    if (ry + rh > H) rh = H - ry;
    if (rw <= 0 || rh <= 0) return;
    const size_t stride = (size_t)W * 4u;
    for (int y = 0; y < rh; ++y) {
        size_t off = (size_t)(ry + y) * stride + (size_t)rx * 4u;
        memcpy(g_frame_rgba + off, g_bg_clean + off, (size_t)rw * 4u);
    }
}

static void composite_rotated_spinner_locked(float angle_rad) {
    const int sz = (int)g_lay.spin_sz;
    const int ox = (int)g_lay.spin_x;
    const int oy = (int)g_lay.spin_y;
    const int stride = (int)g_lay.w * 4;
    const float half = (float)(sz - 1) * 0.5f;
    const float cs = cosf(-angle_rad);
    const float sn = sinf(-angle_rad);

    restore_rect_locked(ox, oy, sz, sz);

    for (int y = 0; y < sz; ++y) {
        float dy = (float)y - half;
        uint8_t *dst_row = g_frame_rgba + (size_t)(oy + y) * (size_t)stride + (size_t)ox * 4u;
        for (int x = 0; x < sz; ++x) {
            float dx = (float)x - half;
            float sx = half + dx * cs - dy * sn;
            float sy = half + dx * sn + dy * cs;
            int x0 = (int)floorf(sx);
            int y0 = (int)floorf(sy);
            if (x0 < 0 || y0 < 0 || x0 + 1 >= sz || y0 + 1 >= sz) continue;
            float fx = sx - (float)x0;
            float fy = sy - (float)y0;
            const uint8_t *p00 = g_spin_rgba + ((size_t)y0 * (size_t)sz + (size_t)x0) * 4u;
            const uint8_t *p10 = p00 + 4u;
            const uint8_t *p01 = p00 + (size_t)sz * 4u;
            const uint8_t *p11 = p01 + 4u;
            float w00 = (1.0f - fx) * (1.0f - fy);
            float w10 = fx * (1.0f - fy);
            float w01 = (1.0f - fx) * fy;
            float w11 = fx * fy;
            float sa = p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11;
            if (sa < 1.0f) continue;
            float sr = p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11;
            float sg = p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11;
            float sb = p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11;
            float a = sa * (1.0f / 255.0f);
            float inv = 1.0f - a;
            uint8_t *d = dst_row + (size_t)x * 4u;
            d[0] = (uint8_t)(sr * a + (float)d[0] * inv + 0.5f);
            d[1] = (uint8_t)(sg * a + (float)d[1] * inv + 0.5f);
            d[2] = (uint8_t)(sb * a + (float)d[2] * inv + 0.5f);
            d[3] = 255u;
        }
    }
}

static void composite_progress_bar_locked(uint32_t permille) {
    const int bx = (int)g_lay.bar_x;
    const int by = (int)g_lay.bar_y;
    const int bw = (int)g_lay.bar_w;
    const int bh = (int)g_lay.bar_h;
    const int stride = (int)g_lay.w * 4;

    restore_rect_locked(bx, by, bw, bh);

    if (permille > 1000u) permille = 1000u;
    int fill_px = (int)((permille * (uint32_t)bw + 500u) / 1000u);
    if (fill_px > bw) fill_px = bw;

    if (fill_px > 0) {
        for (int y = 0; y < bh; ++y) {
            const uint8_t *src_row = g_bar_rgba + (size_t)y * (size_t)bw * 4u;
            uint8_t *dst_row = g_frame_rgba + (size_t)(by + y) * (size_t)stride + (size_t)bx * 4u;
            for (int x = 0; x < fill_px; ++x) {
                const uint8_t *s = src_row + (size_t)x * 4u;
                uint32_t sa = s[3];
                if (fill_px < bw && x == fill_px - 1) sa = (sa * 180u) / 255u;
                blend_pixel(dst_row + (size_t)x * 4u, s[0], s[1], s[2], sa);
            }
        }
    }

    const int px = (int)g_lay.pct_x;
    const int py = (int)g_lay.pct_y;
    const int cw = (int)g_lay.glyph_cell_w;
    const int ch = (int)g_lay.glyph_cell_h;
    restore_rect_locked(px, py, (int)g_lay.pct_max_w, ch);

    uint32_t pct = (permille + 5u) / 10u;
    if (pct > 100u) pct = 100u;
    char buf[8];
    int len = snprintf(buf, sizeof buf, "%u%%", pct);
    int cx = px;
    const int W = (int)g_lay.w;
    const int H = (int)g_lay.h;
    for (int i = 0; i < len; ++i) {
        int gi = (buf[i] >= '0' && buf[i] <= '9') ? (buf[i] - '0') : 10;
        for (int y = 0; y < ch; ++y) {
            int dy = py + y;
            if (dy < 0 || dy >= H) continue;
            const uint8_t *srow = g_digits_rgba + ((size_t)y * (size_t)g_dig_w + (size_t)(gi * cw)) * 4u;
            uint8_t *drow = g_frame_rgba + (size_t)dy * (size_t)stride;
            for (int x = 0; x < cw; ++x) {
                int dx = cx + x;
                if (dx < 0 || dx >= W) continue;
                const uint8_t *s = srow + (size_t)x * 4u;
                blend_pixel(drow + (size_t)dx * 4u, s[0], s[1], s[2], s[3]);
            }
        }
        cx += (int)g_lay.glyph_adv[gi];
    }
}

static uint32_t compute_target_permille(double elapsed_s) {
    uint32_t stage = atomic_load_explicit(&g_boot_stage_permille, memory_order_acquire);
    if (stage >= 1000u) return 1000u;
    uint64_t io = atomic_load_explicit(&g_boot_io_bytes, memory_order_relaxed);
    uint32_t target;
    if (stage < 160u) {
        uint32_t ramp = (uint32_t)(elapsed_s * 16.0);
        target = stage + ramp;
        if (target > 180u) target = 180u;
    } else {
        uint32_t io_bonus = (uint32_t)((io * 340ULL) / (180ULL << 20));
        if (io_bonus > 340u) io_bonus = 340u;
        double t_stall = elapsed_s > 0.8 ? (elapsed_s - 0.8) : 0.0;
        uint32_t time_bonus = (uint32_t)(440.0 * (1.0 - exp(-t_stall / 14.0)) + 0.5);
        target = 160u + io_bonus + time_bonus;
        if (target < stage) target = stage;
        if (target > 940u) target = 940u;
    }
    return target;
}

const uint8_t *ps4_boot_splash_frame(uint32_t *w, uint32_t *h, bool *dirty) {
    if (dirty) *dirty = false;
    if (!ps4_boot_splash_active()) return NULL;
    pthread_mutex_lock(&g_splash_mu);
    if (!splash_decode_locked()) {
        pthread_mutex_unlock(&g_splash_mu);
        return NULL;
    }
    uint64_t now = plat_now_ns();
    if (!g_last_anim_ns || (now - g_last_anim_ns) >= 100000000ULL) { /* ~10 Hz */
        double elapsed_s = (double)(now - g_boot_t0_ns) * 1e-9;
        float angle = (float)fmod(elapsed_s * 3.6651914, 6.2831853); /* 210 deg/s clockwise */
        uint32_t target = compute_target_permille(elapsed_s);
        if (target >= 1000u) {
            g_shown_permille = 1000u;
        } else if (target > g_shown_permille) {
            uint32_t diff = target - g_shown_permille;
            uint32_t step = (diff + 3u) / 4u;
            g_shown_permille += (step > 0u ? step : 1u);
            if (g_shown_permille > target) g_shown_permille = target;
        }
        composite_rotated_spinner_locked(angle);
        composite_progress_bar_locked(g_shown_permille);
        g_last_anim_ns = now;
        if (dirty) *dirty = true;
    }
    if (w) *w = g_lay.w;
    if (h) *h = g_lay.h;
    const uint8_t *ptr = g_frame_rgba;
    pthread_mutex_unlock(&g_splash_mu);
    return ptr;
}

void ps4_boot_splash_free(void) {
    if (atomic_exchange_explicit(&g_splash_freed, true, memory_order_acq_rel)) return;
    pthread_mutex_lock(&g_splash_mu);
    free_decoded_locked();
    pthread_mutex_unlock(&g_splash_mu);
}
