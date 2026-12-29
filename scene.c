/* Sunroom: a quiet room, a window, and a day going by. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "scene.h"

#define PI 3.14159265f
#define FOC 420.0f
#define HOR 192
#define EYE 1.25f
#define ZB 4.0f
#define XS 2.5f
#define WX 1.55f
#define WY0 0.66f
#define WY1 2.36f
#define MULY 1.70f
/* window rectangle on screen */
#define GL ((int)(W / 2 - WX * FOC / ZB))
#define GR ((int)(W / 2 + WX * FOC / ZB))
#define GT ((int)(HOR - (WY1 - EYE) * FOC / ZB))
#define GB ((int)(HOR - (WY0 - EYE) * FOC / ZB))

typedef struct { int r, g, b; } C;
enum { O_SKY, O_FAR, O_MID, O_HILL, O_LAKE, O_SHORE, O_PINE, O_BARK, O_BLOSSOM, O_FLOWER, O_CABIN, O_ROOF, O_LAMP, NMAT };

static float hour = 7.0f, t_total = 0;
static int speed = 1, show_clock = 1;
/* 0 = real-date AUTO, 1 = force ON, 2 = force OFF. */
static int holiday_mode = 0, holiday_date_valid = 0;
static int holiday_month = 0, holiday_day = 0, holiday_active = 0;
/* Cat care: Circle first fills food, then water. Progress persists for this session. */
static int cat_food_done = 0, cat_water_done = 0, cat_care_action = 0;
static float cat_care_timer = 0.0f;
static const float speeds[4] = { 0.0f, 0.05f, 0.2f, 1.0f };
static int weather = CLEAR;
static float cloud = 0.1f, rain = 0, mist = 0, snow = 0, cover = 0, wet = 0;
static float hold = 60, flash = 0, thunder = 0, cloudx = 0;
static unsigned int seed = 12345;
/* wind: 0 still .. about 1 in a storm. Phases are accumulated so motion never jumps. */
static float wind = 0.2f, gust = 0.2f, sway = 0, ripple = 0, drift = 0;

static unsigned char base[H][W][3];
static unsigned char isglass[H][W], kind[H][W]; /* kind: 0 wall, 1 floor, 2 side, 3 frame/cloth */
static unsigned char glowmap[H][W];
/* the view is stored anti-aliased: two materials per pixel and their mix */
typedef struct { unsigned char m, slope, snow, haze; } Texel;
static Texel va[H][W], vb[H][W];
static unsigned char vmix[H][W], omat[H][W];
static unsigned char noise[128][512];
static unsigned int litbuf[2][H][W];
static int front = 0, lit_row = 0;

static unsigned int rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static float frnd(void) { return (rnd() & 0xffff) / 65535.0f; }
/* Audio randomness is isolated so audio buffer timing cannot alter world weather. */
static unsigned int audio_seed = 0x6D2B79F5u;
static unsigned int audio_rnd(void) {
    audio_seed ^= audio_seed << 13;
    audio_seed ^= audio_seed >> 17;
    audio_seed ^= audio_seed << 5;
    return audio_seed;
}
static float audio_frnd(void) { return (audio_rnd() & 0xffff) / 65535.0f; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static void holiday_refresh(void) {
    if (holiday_mode == 1) holiday_active = 1;
    else if (holiday_mode == 2) holiday_active = 0;
    else holiday_active = holiday_date_valid &&
        ((holiday_month == 12 && holiday_day >= 1 && holiday_day <= 31) ||
         (holiday_month == 1 && holiday_day >= 1 && holiday_day <= 6));
}
void scene_set_real_date(int month, int day, int valid) {
    holiday_date_valid = valid && month >= 1 && month <= 12 && day >= 1 && day <= 31;
    holiday_month = holiday_date_valid ? month : 0;
    holiday_day = holiday_date_valid ? day : 0;
    holiday_refresh();
}
void scene_cycle_holiday_mode(void) {
    holiday_mode = (holiday_mode + 1) % 3;
    holiday_refresh();
}
static int clampi(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static C rgb(int r, int g, int b) { C c = { r, g, b }; return c; }
static C mix(C a, C b, float t) {
    t = clampf(t, 0, 1);
    return rgb(a.r + (int)((b.r - a.r) * t), a.g + (int)((b.g - a.g) * t), a.b + (int)((b.b - a.b) * t));
}
static unsigned int pack(int r, int g, int b) {
    return 0x80000000u | (clampi(b) << 16) | (clampi(g) << 8) | clampi(r);
}
static float hashf(int x, int y) {
    unsigned int n = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return ((n ^ (n >> 16)) & 0xffff) / 65535.0f;
}
static float vnoise(float x, float y, int wrap) {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    int x0 = wrap ? ((xi % wrap) + wrap) % wrap : xi, x1 = wrap ? (x0 + 1) % wrap : xi + 1;
    float a = hashf(x0, yi), b = hashf(x1, yi), c = hashf(x0, yi + 1), d = hashf(x1, yi + 1);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

/* ------------------------------------------------------------------ */
static void sun_dir(float *sx, float *sy, float *sz) {
    float p = (hour - 6.0f) / 12.0f;
    *sx = cosf(PI * p) * 0.7f;
    *sy = sinf(PI * p) * 1.0f + 0.14f;
    *sz = 0.75f;
}
static float window_light(float x, float y, float z, float sx, float sy, float sz) {
    float t = (ZB - z) / sz, hx = x + sx * t, hy = y + sy * t;
    float e = 0.02f + t * 0.022f;
    float ax = fabsf(hx);
    if (ax > WX || hy < WY0 || hy > WY1) return 0;
    return clampf((WX - ax) / e, 0, 1) * clampf((hy - WY0) / e, 0, 1) * clampf((WY1 - hy) / e, 0, 1)
         * clampf((ax - 0.03f) / e, 0, 1) * clampf((fabsf(hy - MULY) - 0.025f) / e, 0, 1);
}

static void build_room(void) {
    int x, y;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            float dx = (x - W / 2 + 0.5f) / FOC, dy = (HOR - y - 0.5f) / FOC;
            float z = ZB;
            int s = 0;
            if (dy < 0 && EYE / -dy < z) { z = EYE / -dy; s = 1; }
            if (fabsf(dx) > 0.0001f && XS / fabsf(dx) < z) { z = XS / fabsf(dx); s = 2; }
            float X = dx * z, Y = EYE + dy * z, ax = fabsf(X), ao = 1;
            float n = vnoise(x * 0.5f, y * 0.5f, 0) - 0.5f;
            C c;
            if (s == 1) {
                int plank = (int)floorf((X + 10) / 0.24f);
                float f = fmodf(X + 10, 0.24f);
                float grain = vnoise(X * 60 + plank * 17, z * 3.5f, 0) * 0.6f + vnoise(X * 160, z * 9, 0) * 0.4f;
                c = mix(rgb(126, 80, 48), rgb(184, 128, 80), grain * 0.8f + hashf(plank, 3) * 0.35f - 0.1f);
                if (f < 0.008f || fmodf(z + plank * 0.53f, 1.3f) < 0.01f) c = rgb(88, 54, 34);
                float rx = X / 1.45f, rz = (z - 2.65f) / 0.68f, r = rx * rx + rz * rz;
                if (r < 1) {
                    float ang = atan2f(rz, rx), rr = sqrtf(r);
                    c = rgb(170, 82, 74);
                    if (rr > 0.90f) c = rgb(108, 54, 60);
                    else if (rr > 0.80f) c = sinf(ang * 36) > 0 ? rgb(226, 208, 170) : rgb(150, 76, 70);
                    else if (rr > 0.74f) c = rgb(226, 208, 170);
                    else if (rr > 0.34f && rr < 0.40f) c = rgb(208, 164, 110);
                    else if (rr < 0.34f && sinf(ang * 8) * 0.12f + 0.2f > rr) c = rgb(214, 180, 128);
                    n *= 3.0f;
                }
                ao = clampf((ZB - z) * 2.2f + 0.55f, 0, 1) * clampf((XS - ax) * 2.0f + 0.55f, 0, 1);
            } else {
                c = s == 2 ? rgb(190, 170, 146) : rgb(218, 202, 174);
                c = mix(c, rgb(206, 186, 158), vnoise(x * 0.04f, y * 0.04f, 0) * 0.6f);
                if (Y < 0.82f && !(s == 0 && ax < WX)) { /* wainscot */
                    c = s == 2 ? rgb(112, 122, 108) : rgb(128, 140, 122);
                    float m = fmodf((s == 2 ? z : X) + 10, 0.3f);
                    if (m < 0.012f) c = mix(c, rgb(50, 56, 50), 0.6f);
                    else if (m < 0.024f) c = mix(c, rgb(230, 232, 210), 0.3f);
                    if (Y > 0.78f) c = rgb(168, 140, 108);
                }
                if (Y < 0.09f) c = rgb(108, 78, 56);
                ao = clampf(Y * 1.8f + 0.62f, 0, 1) * clampf((2.9f - Y) * 0.8f + 0.55f, 0, 1);
                if (s == 0) ao *= clampf((XS - ax) * 1.4f + 0.62f, 0, 1);
                else ao *= clampf((ZB - z) * 1.4f + 0.62f, 0, 1);
            }
            kind[y][x] = s;
            if (s == 0) {
                if (ax < WX + 0.09f && Y > WY0 - 0.09f && Y < WY1 + 0.09f) {
                    c = mix(rgb(132, 86, 54), rgb(164, 112, 72), vnoise(X * 8, Y * 90, 0));
                    if (ax > WX + 0.07f || Y > WY1 + 0.07f) c = rgb(186, 138, 92);
                    kind[y][x] = 3; ao = 1;
                }
                if (ax < WX + 0.17f && Y > WY0 - 0.14f && Y < WY0 - 0.05f) {
                    c = Y > WY0 - 0.07f ? rgb(198, 150, 102) : rgb(128, 86, 56); kind[y][x] = 3; ao = 1;
                }
                if (ax < WX && Y > WY0 && Y < WY1) {
                    if (ax < 0.028f || fabsf(Y - MULY) < 0.022f) c = rgb(150, 102, 66);
                    else isglass[y][x] = 1;
                    ao = 1;
                }
                /* linen curtains */
                float w = 0.34f - 0.12f * clampf(1 - fabsf(Y - 1.1f) * 2.2f, 0, 1); /* tied back */
                if (ax > WX + 0.34f - w - 0.04f && ax < WX + 0.36f && Y > 0.30f && Y < 2.54f) {
                    float fold = sinf((ax - WX) / w * 17.0f);
                    c = rgb(200 + (int)(fold * 30), 172 + (int)(fold * 29), 138 + (int)(fold * 25));
                    if (fabsf(Y - 1.1f) < 0.035f) c = rgb(150, 82, 66);
                    isglass[y][x] = 0; kind[y][x] = 3; ao = 1;
                }
                if (ax < WX + 0.52f && Y > 2.52f && Y < 2.57f) { c = Y > 2.55f ? rgb(150, 112, 80) : rgb(86, 62, 44); kind[y][x] = 3; ao = 1; }
                /* shelf with books, and a small picture */
                if (X > 1.98f && X < 2.47f) {
                    if (Y > 1.66f && Y < 1.71f) { c = rgb(140, 96, 62); kind[y][x] = 3; }
                    if (Y > 1.62f && Y <= 1.66f) ao *= 0.7f;
                    int b = (int)((X - 2.00f) / 0.052f);
                    if (b >= 0 && b < 8 && Y >= 1.71f && Y < 1.92f + 0.12f * hashf(b, 9) && fmodf(X - 2.00f, 0.052f) > 0.008f) {
                        static const unsigned char bk[5][3] = { {160,70,62}, {72,104,122}, {198,164,96}, {92,122,86}, {214,204,184} };
                        int k = (int)(hashf(b, 4) * 4.99f);
                        c = rgb(bk[k][0], bk[k][1], bk[k][2]);
                        if (fabsf(Y - 1.86f) < 0.008f) c = rgb(232, 214, 160);
                        kind[y][x] = 3;
                    }
                }
                if (X > -2.47f && X < -1.98f && Y > 1.62f && Y < 2.12f) {
                    c = rgb(120, 82, 54);
                    if (X > -2.43f && X < -2.02f && Y > 1.66f && Y < 2.08f) {
                        c = mix(rgb(244, 190, 150), rgb(150, 180, 200), (Y - 1.66f) * 2.4f);
                        float d = (X + 2.13f) * (X + 2.13f) + (Y - 1.93f) * (Y - 1.93f);
                        if (d < 0.0045f) c = rgb(252, 232, 180);
                        if (Y < 1.82f + 0.06f * sinf(X * 11)) c = rgb(104, 132, 112);
                        if (Y < 1.74f + 0.04f * sinf(X * 17 + 1)) c = rgb(72, 96, 86);
                    }
                    kind[y][x] = 3;
                }
            }
            float vx = (x - W / 2) / (W * 0.5f), vy = (y - H / 2) / (H * 0.5f);
            ao *= 1.04f - 0.16f * (vx * vx + vy * vy);
            base[y][x][0] = clampi((int)((c.r + n * 9) * ao));
            base[y][x][1] = clampi((int)((c.g + n * 9) * ao));
            base[y][x][2] = clampi((int)((c.b + n * 9) * ao));
            float gx = (x - 78) / 200.0f, gy = (y - 190) / 180.0f, gd = gx * gx + gy * gy;
            glowmap[y][x] = gd < 1 ? (unsigned char)((1 - gd) * (1 - gd) * 170) : 0;
        }
}

/* the view, painted once at double resolution */
#define SW 340
#define SH 190
static Texel big[SH * 2][SW * 2];
static int vw, vh; /* size of the painted area */

static void dab(int x, int y, int m, float slope, float snw, float haze) {
    if (x < 0 || y < 0 || x >= vw || y >= vh) return;
    Texel *t = &big[y][x];
    t->m = m;
    t->slope = (unsigned char)clampf(128 + slope * 127, 0, 255);
    t->snow = (unsigned char)clampf(snw * 255, 0, 255);
    t->haze = (unsigned char)clampf(haze * 255, 0, 255);
}
static float fbm(float x, float y) {
    return vnoise(x, y, 0) * 0.55f + vnoise(x * 2.1f, y * 2.1f, 0) * 0.28f + vnoise(x * 4.3f, y * 4.3f, 0) * 0.17f;
}
/* a mountain range: peaks with spurs, gullies lit from one side, snow in the hollows */
typedef struct { float x, h, w; } Peak;
static void range(int m, const Peak *pk, int np, float baseline, float rough, float snowline, float haze) {
    int x, y, i;
    for (x = 0; x < vw; x++) {
        float best = 0, side = 0;
        for (i = 0; i < np; i++) {
            float d = (x - pk[i].x * vw) / (pk[i].w * vw);
            float h = pk[i].h * vh * (1 - powf(fabsf(d), 0.85f));
            if (h > best) { best = h; side = d; }
        }
        float top = baseline - best - (fbm(x * 0.035f, m * 7.0f) - 0.5f) * rough - (fbm(x * 0.14f, m * 3.0f) - 0.5f) * rough * 0.35f;
        for (y = (int)top; y < baseline + 2; y++) {
            float depth = (y - top) / (baseline - top + 1);
            /* spurs run down and away from the summit */
            float u = x * 0.045f - (side < 0 ? -1 : 1) * y * 0.035f
                      + (fbm(x * 0.05f, y * 0.06f) - 0.5f) * 0.55f;
            float ridge = 1 - fabsf(fbm(u * 1.6f, y * 0.012f + m) * 2 - 1);
            float ridge2 = 1 - fabsf(fbm(u * 1.6f + 0.22f, y * 0.012f + m) * 2 - 1);
            float face = clampf((ridge2 - ridge) * 4.5f + side * 1.3f + (fbm(x * 0.22f, y * 0.22f) - 0.5f) * 0.8f, -1, 1);
            float cap = snowline + (fbm(u * 3.0f, y * 0.05f) - 0.5f) * 0.55f + (ridge - 0.6f) * 0.35f;
            float snw = clampf((cap - depth) * 7.0f, 0, 1);
            if (snowline <= 0) snw = 0.35f + fbm(x * 0.06f, y * 0.12f) * 0.65f;
            dab(x, y, m, face, snw, haze + depth * depth * 0.38f);
        }
    }
}
/* snow == -1 marks "keeps none of its own": real snow comes from the weather */
static void pine(float cx, float foot, float h, float haze) {
    int x, y;
    float top = foot - h;
    for (y = (int)(foot - h * 0.12f); y < foot + 1; y++)
        for (x = (int)(cx - h * 0.025f - 1); x <= (int)(cx + h * 0.025f + 1); x++) dab(x, y, O_BARK, x < cx ? 0.4f : -0.4f, 0, haze);
    for (y = (int)top; y < foot - h * 0.06f; y++) {
        float k = (y - top) / h;
        float tiers = 9.0f;
        for (x = (int)(cx - h * 0.3f); x <= (int)(cx + h * 0.3f); x++) {
            float d = (x - cx) / (h * 0.27f * k + 1.2f);
            if (fabsf(d) > 1.25f) continue;
            /* boughs droop toward their tips */
            float t = fmodf(k * tiers - fabsf(d) * 0.75f + vnoise(x * 0.11f, cx, 0) * 0.35f + 4, 1.0f);
            float edge = 0.42f + t * 0.62f + (vnoise(x * 0.55f, y * 0.4f + cx, 0) - 0.5f) * 0.45f;
            if (fabsf(d) > edge) continue;
            float needle = vnoise(x * 0.7f, y * 0.45f, 0) - 0.5f;
            float face = clampf(d * 0.75f + needle * 1.1f + (0.5f - t) * 0.7f, -1, 1);
            float snw = clampf((0.45f - t) * 3.2f + needle * 1.2f, 0, 1);
            dab(x, y, O_PINE, face, snw, haze);
        }
    }
}
static void limb(float x0, float y0, float x1, float y1, float r0, float r1) {
    int i, x, y, n = (int)(fabsf(x1 - x0) + fabsf(y1 - y0)) + 1;
    for (i = 0; i <= n; i++) {
        float k = i / (float)n, px = x0 + (x1 - x0) * k, py = y0 + (y1 - y0) * k, r = r0 + (r1 - r0) * k;
        for (y = (int)(py - r); y <= (int)(py + r); y++)
            for (x = (int)(px - r); x <= (int)(px + r); x++)
                if ((x - px) * (x - px) + (y - py) * (y - py) <= r * r)
                    dab(x, y, O_BARK, clampf((px - x) / (r + 0.5f) + (vnoise(x * 0.6f, y * 0.15f, 0) - 0.5f), -1, 1), r > 2 ? (y < py - r * 0.4f) : 0, 0);
    }
}
static void blossom_cluster(float cx, float cy, float r, int id) {
    int i;
    for (i = 0; i < (int)(r * r * 0.5f); i++) {
        float a = hashf(i, id) * 2 * PI, d = sqrtf(hashf(i, id + 1)) * r;
        float x = cx + cosf(a) * d * 1.3f, y = cy + sinf(a) * d * 0.8f;
        float face = clampf(-(x - cx) / r * 0.6f - (y - cy) / r * 0.8f + (hashf(i, id + 2) - 0.5f), -1, 1);
        float snw = clampf(-(y - cy) / r * 1.6f, 0, 1);
        int u, v;
        for (v = -1; v <= 1; v++)
            for (u = -1; u <= 1; u++)
                if (abs(u) + abs(v) < 2) dab((int)x + u, (int)y + v, O_BLOSSOM, face, snw, 0);
    }
}
static int cabin_x, cabin_y; /* screen position of the chimney */
static void build_view(void) {
    int x, y, i, j;
    int gl = GL, gt = GT;
    vw = (GR - gl + 1) * 2; vh = (GB - gt + 1) * 2;
    if (vw > SW * 2) vw = SW * 2;
    if (vh > SH * 2) vh = SH * 2;
    float shore = vh * 0.73f; /* far edge of the lake */
    for (y = 0; y < vh; y++) for (x = 0; x < vw; x++) dab(x, y, O_SKY, 0, 0, 0);

    static const Peak back[3] = { {0.08f, 0.40f, 0.30f}, {0.62f, 0.44f, 0.30f}, {0.97f, 0.38f, 0.26f} };
    static const Peak main_[2] = { {0.33f, 0.62f, 0.40f}, {0.80f, 0.47f, 0.30f} };
    static const Peak mid[4] = { {0.02f, 0.30f, 0.30f}, {0.55f, 0.16f, 0.25f}, {0.93f, 0.27f, 0.30f}, {0.30f, 0.12f, 0.25f} };
    range(O_FAR, back, 3, shore, 20, 0.42f, 0.48f);
    range(O_FAR, main_, 2, shore, 26, 0.50f, 0.14f);
    range(O_MID, mid, 4, shore, 22, 0, 0.20f);
    /* forested foothills */
    for (x = 0; x < vw; x++) {
        float top = shore - vh * (0.035f + 0.075f * fbm(x * 0.012f, 11));
        for (y = (int)top; y < shore + 2; y++) dab(x, y, O_HILL, (fbm(x * 0.16f, y * 0.1f) - 0.5f) * 2.4f, 0.55f + fbm(x * 0.2f, y * 0.2f) * 0.4f, 0.12f);
    }
    for (i = 0; i < 170; i++) {
        float px = hashf(i, 1) * vw, h = 9 + hashf(i, 3) * 15;
        if (fbm(px * 0.02f, 4) > 0.42f) pine(px, shore + 1 - hashf(i, 2) * 3, h, 0.10f);
    }
    /* lake */
    for (y = (int)shore; y < vh; y++) for (x = 0; x < vw; x++) dab(x, y, O_LAKE, 0, 0, 0);
    /* near meadows, left and right */
    for (x = 0; x < vw; x++) {
        float fx = x / (float)vw;
        float land = vh - vh * (0.025f + 0.13f * expf(-fx * fx * 14) + 0.17f * expf(-(fx - 1) * (fx - 1) * 11))
                     - (fbm(x * 0.05f, 21) - 0.5f) * 8;
        for (y = (int)land; y < vh; y++) {
            float blade = vnoise(x * 0.8f, y * 0.25f, 0) - 0.5f;
            float roll = fbm(x * 0.02f, y * 0.05f) - 0.5f;
            dab(x, y, O_SHORE, clampf(blade * 1.3f + roll * 1.6f + (y < land + 3 ? 0.6f : 0), -1, 1), 1, 0);
        }
        if (hashf(x, 33) > 0.55f) { /* flowers */
            int fy = (int)(land + 4 + hashf(x, 34) * (vh - land));
            float kind = hashf(x, 35) * 2 - 1;
            dab(x, fy, O_FLOWER, kind, 0.8f, 0); dab(x + 1, fy, O_FLOWER, kind, 0.8f, 0);
            dab(x, fy + 1, O_FLOWER, kind, 0.8f, 0); dab(x + 1, fy + 1, O_FLOWER, kind, 0.8f, 0);
        }
    }
    /* a little cabin on the right shore */
    {
        int cx = (int)(vw * 0.70f), cy = (int)(vh * 0.855f);
        for (y = cy - 26; y < cy - 12; y++) for (x = cx + 8; x < cx + 14; x++) dab(x, y, O_CABIN, -0.6f, 0, 0);
        for (y = cy - 14; y < cy + 2; y++)
            for (x = cx - 20; x <= cx + 20; x++) dab(x, y, O_CABIN, (y % 4 == 0) ? -0.7f : x > cx + 8 ? -0.3f : 0.25f, 0, 0);
        for (y = cy - 30; y < cy - 12; y++) {
            int hw = (int)((y - (cy - 30)) * 1.45f) + 2;
            for (x = cx - hw; x <= cx + hw; x++) if (!(x >= cx + 8 && x < cx + 14 && y < cy - 22)) dab(x, y, O_ROOF, y < cy - 15 ? (x < cx ? 0.5f : -0.2f) : -0.8f, 1, 0);
        }
        for (j = -13; j <= 7; j += 20)
            for (y = cy - 9; y < cy - 2; y++)
                for (x = cx + j; x < cx + j + 7; x++) dab(x, y, O_LAMP, (x == cx + j + 3) ? -1 : 0, 0, 0);
        for (y = cy - 8; y < cy + 2; y++) for (x = cx - 3; x < cx + 4; x++) dab(x, y, O_BARK, -0.3f, 0, 0);
        cabin_x = gl + (cx + 11) / 2; cabin_y = gt + (cy - 27) / 2;
    }
    pine(vw * 0.965f, vh - 4, vh * 0.70f, 0);
    pine(vw * 0.875f, vh - 16, vh * 0.46f, 0.04f);
    pine(vw * 0.80f, vh - 30, vh * 0.25f, 0.06f);
    pine(vw * 0.925f, vh - 2, vh * 0.34f, 0);
    /* blossom tree leaning in from the left */
    {
        float tx = vw * 0.085f, ty = vh - 6.0f;
        limb(tx, ty, tx + 6, ty - vh * 0.22f, 8, 6);
        limb(tx + 6, ty - vh * 0.22f, tx - 4, ty - vh * 0.42f, 6, 4);
        limb(tx + 6, ty - vh * 0.22f, tx + 46, ty - vh * 0.36f, 4.5f, 2);
        limb(tx - 4, ty - vh * 0.42f, tx + 30, ty - vh * 0.54f, 3.5f, 1.5f);
        limb(tx - 4, ty - vh * 0.42f, tx - 30, ty - vh * 0.52f, 3.5f, 1.5f);
        static const float cl[11][3] = { {-30, 0.55f, 24}, {-2, 0.60f, 28}, {30, 0.55f, 23}, {50, 0.39f, 19}, {20, 0.44f, 21},
            {-18, 0.45f, 24}, {66, 0.34f, 11}, {8, 0.69f, 19}, {-36, 0.38f, 17}, {42, 0.60f, 11}, {-22, 0.65f, 17} };
        for (i = 0; i < 11; i++) blossom_cluster(tx + cl[i][0], ty - vh * cl[i][1], cl[i][2], 100 + i * 3);
    }

    /* shrink 2x2 down to screen pixels, keeping the two main materials */
    for (y = 0; y < vh / 2; y++)
        for (x = 0; x < vw / 2; x++) {
            Texel q[4] = { big[y * 2][x * 2], big[y * 2][x * 2 + 1], big[y * 2 + 1][x * 2], big[y * 2 + 1][x * 2 + 1] };
            int first = q[0].m, na = 0, nb = 0, k;
            int sa[3] = { 0, 0, 0 }, sb[3] = { 0, 0, 0 }, other = -1;
            for (k = 0; k < 4; k++) {
                if (q[k].m == first) { na++; sa[0] += q[k].slope; sa[1] += q[k].snow; sa[2] += q[k].haze; }
                else { other = q[k].m; nb++; sb[0] += q[k].slope; sb[1] += q[k].snow; sb[2] += q[k].haze; }
            }
            Texel A = { (unsigned char)first, (unsigned char)(sa[0] / na), (unsigned char)(sa[1] / na), (unsigned char)(sa[2] / na) };
            Texel B = A;
            if (nb) { B.m = other; B.slope = sb[0] / nb; B.snow = sb[1] / nb; B.haze = sb[2] / nb; }
            va[y + gt][x + gl] = A; vb[y + gt][x + gl] = B;
            vmix[y + gt][x + gl] = nb * 64;
            omat[y + gt][x + gl] = na >= nb ? A.m : B.m;
        }

    for (y = 0; y < 128; y++)
        for (x = 0; x < 512; x++) {
            /* billows: every octave tiles across 512 */
            float v = vnoise(x / 64.0f, y / 26.0f, 8) * 0.50f + vnoise(x / 32.0f, y / 13.0f, 16) * 0.25f
                    + vnoise(x / 16.0f, y / 8.0f, 32) * 0.14f + vnoise(x / 8.0f, y / 5.0f, 64) * 0.07f
                    + vnoise(x / 4.0f, y / 3.0f, 128) * 0.04f;
            noise[y][x] = (unsigned char)(v * 255);
        }
}

/* ---- time of day ---- */
typedef struct { float h; C top, low, amb, sun; } Key;
static const Key keys[] = {
    { 0.0f,  {6, 10, 34},    {26, 36, 78},   {60, 70, 116},  {0, 0, 0} },
    { 5.0f,  {24, 28, 70},   {90, 66, 112},  {76, 76, 118},  {0, 0, 0} },
    { 6.3f,  {92, 116, 186}, {255, 172, 140},{152, 122, 132},{255, 146, 84} },
    { 8.0f,  {92, 160, 232}, {216, 232, 244},{180, 172, 168},{255, 212, 142} },
    { 12.0f, {52, 128, 228}, {176, 220, 250},{196, 196, 198},{255, 242, 206} },
    { 16.0f, {88, 148, 220}, {248, 222, 186},{186, 166, 148},{255, 198, 112} },
    { 17.7f, {96, 80, 160},  {255, 128, 76}, {146, 100, 108},{255, 112, 52} },
    { 19.2f, {26, 30, 82},   {118, 70, 116}, {86, 78, 124},  {0, 0, 0} },
    { 24.0f, {6, 10, 34},    {26, 36, 78},   {60, 70, 116},  {0, 0, 0} },
};
/* everything derived from the clock and the weather */
static struct { C top, low, amb, sun; float day, strength, lamp; } E;

static void environment(void) {
    int i = 0;
    while (i < 7 && hour >= keys[i + 1].h) i++;
    float k = (hour - keys[i].h) / (keys[i + 1].h - keys[i].h);
    E.top = mix(keys[i].top, keys[i + 1].top, k);
    E.low = mix(keys[i].low, keys[i + 1].low, k);
    E.amb = mix(keys[i].amb, keys[i + 1].amb, k);
    E.sun = mix(keys[i].sun, keys[i + 1].sun, k);
    E.day = (hour < 5.4f || hour > 18.6f) ? 0 : clampf(sinf(PI * (hour - 5.4f) / 13.2f) * 2.2f, 0, 1);
    C grey = rgb((int)(36 + 128 * E.day), (int)(44 + 132 * E.day), (int)(66 + 132 * E.day));
    float over = cloud * (1 - snow * 0.3f);
    E.top = mix(E.top, mix(grey, rgb(20, 24, 40), 0.3f), over * 0.85f);
    E.low = mix(E.low, grey, over * 0.75f);
    E.amb = mix(E.amb, rgb(E.amb.r * 3 / 4, E.amb.g * 4 / 5, E.amb.b * 9 / 10), rain);
    E.amb = mix(E.amb, rgb(E.amb.r * 9 / 10, E.amb.g, E.amb.b * 9 / 8), cover * 0.8f);
    E.strength = clampf(1 - cloud * 1.15f, 0, 1) * (1 - mist * 0.6f);
    E.lamp = clampf(1 - E.day * 1.6f + rain * 0.35f + snow * 0.45f, 0, 1);
}

/* room lighting is refreshed a band at a time into the back buffer */
static void light_rows(int n) {
    int back = front ^ 1, x;
    float sx, sy, sz;
    sun_dir(&sx, &sy, &sz);
    int up = hour > 6.0f && hour < 18.0f && E.strength > 0.01f;
    int sr = (int)(E.sun.r * E.strength * 0.72f), sg = (int)(E.sun.g * E.strength * 0.62f), sb = (int)(E.sun.b * E.strength * 0.48f);
    int li = (int)(E.lamp * 256);
    while (n-- > 0 && lit_row < H) {
        int y = lit_row++;
        float dy = (HOR - y - 0.5f) / FOC;
        float dz = dy < -0.001f ? EYE / -dy : ZB;
        for (x = 0; x < W; x++) {
            int m = 0;
            float dx = (x - W / 2 + 0.5f) / FOC, z = dz < ZB ? dz : ZB;
            if (fabsf(dx) * z > XS) z = XS / fabsf(dx);
            if (up && z < ZB - 0.01f && !(x & 1)) /* sun coverage at half width */
                m = (int)(window_light(dx * z, EYE + dy * z, z, sx, sy, sz) * 255);
            else if (up && (x & 1)) m = -1;
            static int prev;
            if (m < 0) m = prev; else prev = m;
            int lg = (glowmap[y][x] * li) >> 8;
            int r = (base[y][x][0] * (E.amb.r + lg + ((sr * m) >> 8))) >> 8;
            int g = (base[y][x][1] * (E.amb.g + ((lg * 176) >> 8) + ((sg * m) >> 8))) >> 8;
            int b = (base[y][x][2] * (E.amb.b + ((lg * 76) >> 8) + ((sb * m) >> 8))) >> 8;
            /* polished floor mirrors the window */
            if (kind[y][x] == 1 && dz < ZB) {
                float hx = dx * ZB, hy = -dy * ZB - EYE;
                float e = clampf((WX - fabsf(hx)) * 6, 0, 1) * clampf((hy - WY0) * 4, 0, 1) * clampf((WY1 - hy) * 4, 0, 1);
                if (e > 0) {
                    int a = (int)(e * (26 + 14 * vnoise(x * 0.06f, y * 0.5f, 0)));
                    r += ((E.low.r - r) * a) >> 8; g += ((E.low.g - g) * a) >> 8; b += ((E.low.b - b) * a) >> 8;
                }
            }
            litbuf[back][y][x] = pack(r, g, b);
        }
    }
    if (lit_row >= H) { lit_row = 0; front = back; }
}

/* ---- drawing helpers ---- */
static unsigned int *F;
static void put(int x, int y, C c, int a) {
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) return;
    unsigned int o = F[y * W + x];
    int r = o & 255, g = (o >> 8) & 255, b = (o >> 16) & 255;
    if (a > 256) a = 256;
    r += ((c.r - r) * a) >> 8; g += ((c.g - g) * a) >> 8; b += ((c.b - b) * a) >> 8;
    F[y * W + x] = 0x80000000u | (b << 16) | (g << 8) | r;
}
static void gput(int x, int y, C c, int a) {
    if (x >= 0 && y >= 0 && x < W && y < H && isglass[y][x]) put(x, y, c, a);
}
static void rect(float x0, float y0, float x1, float y1, C c, int a) {
    int x, y;
    for (y = (int)y0; y < (int)y1; y++) for (x = (int)x0; x < (int)x1; x++) put(x, y, c, a);
}
/* smooth edged, softly shaded ellipse; rim = backlight from the window */
static void blob(float cx, float cy, float rx, float ry, C c, C rim, int alpha) {
    int x, y;
    float mr = rx < ry ? rx : ry;
    for (y = (int)(cy - ry) - 1; y <= (int)(cy + ry) + 1; y++)
        for (x = (int)(cx - rx) - 1; x <= (int)(cx + rx) + 1; x++) {
            float u = (x - cx) / rx, v = (y - cy) / ry, d = u * u + v * v;
            if (d >= 1.2f) continue;
            float s = sqrtf(d), cov = clampf((1 - s) * mr + 0.5f, 0, 1);
            if (cov <= 0) continue;
            float sh = 1.06f - v * 0.16f - d * 0.20f;
            float edge = clampf((s - 0.62f) * 2.6f, 0, 1) * clampf(-v - u * 0.2f, 0, 1);
            put(x, y, rgb(clampi((int)(c.r * sh + rim.r * edge)), clampi((int)(c.g * sh + rim.g * edge)),
                          clampi((int)(c.b * sh + rim.b * edge))), (int)(cov * alpha));
        }
}
/* soft round spot on the glass */
static void spot(float cx, float cy, float r, C c, int a) {
    int x, y;
    float inv = 1.0f / (r * r);
    for (y = (int)(cy - r); y <= (int)(cy + r) + 1; y++)
        for (x = (int)(cx - r); x <= (int)(cx + r) + 1; x++) {
            float d = ((x - cx) * (x - cx) + (y - cy) * (y - cy)) * inv;
            if (d < 1) gput(x, y, c, (int)(a * clampf((1 - d) * 1.8f, 0, 1)));
        }
}

/* ---- the window ---- */
static void draw_window(void) {
    int x, y, i;
    int gl = GL, gr = GR, gt = GT, gb = GB;
    float ww = gr - gl, wh = gb - gt, day = E.day;
    int shore = gt + (int)(wh * 0.73f) + 1;
    C top = E.top, low = E.low;
    float dusk = E.day * clampf(1.25f - fabsf(sinf(PI * (hour - 6) / 12)) * 2.0f, 0, 1);
    C sunc = mix(rgb(150, 170, 232), mix(E.sun, rgb(255, 250, 236), 0.45f), E.day);
    C white = mix(rgb(120, 138, 190), rgb(246, 250, 255), E.day);
    white = mix(white, E.sun, dusk * 0.45f);
    C shadow = mix(rgb(16, 22, 52), mix(top, rgb(70, 84, 130), 0.5f), E.day);
    C haze = mix(low, top, 0.25f);
    float p = (hour >= 6 && hour < 18) ? (hour - 6) / 12 : fmodf(hour + 6, 24) / 12;
    float from = 1 - 2 * p; /* +1 light from the right, -1 from the left */
    float direct = clampf(1 - cloud * 0.9f, 0.12f, 1) * (0.25f + 0.75f * E.day);

    /* one colour table per frame: material x slope x snow */
    static C lut[NMAT][32][9];
    static const unsigned char albedo[NMAT][3] = {
        {0, 0, 0}, {112, 118, 148}, {66, 104, 96}, {44, 84, 70}, {0, 0, 0}, {110, 146, 70}, {38, 90, 62},
        {92, 68, 58}, {242, 168, 192}, {250, 224, 110}, {150, 100, 66}, {168, 70, 58}, {70, 62, 60} };
    int m, i2, j2;
    for (m = 1; m < NMAT; m++)
        for (i2 = 0; i2 < 32; i2++) {
            float sl = (i2 - 15.5f) / 15.5f;
            float lightness = clampf(sl * from * 1.5f + 0.12f * fabsf(sl), -1, 1);
            C al = rgb(albedo[m][0], albedo[m][1], albedo[m][2]);
            if (m == O_FLOWER) al = sl < -0.3f ? rgb(246, 244, 232) : sl > 0.4f ? rgb(226, 108, 130) : al;
            if (m == O_FLOWER) lightness = 0.2f;
            if (m == O_PINE || m == O_SHORE) lightness = clampf(lightness + sl * 0.35f, -1, 1);
            /* ambient, then sunlight on the faces that see it */
            float ar = 0.16f + 0.62f * E.day + (lightness < 0 ? lightness * 0.22f : 0);
            C c = rgb((int)(al.r * ar), (int)(al.g * ar), (int)(al.b * (ar + 0.06f)));
            c = mix(c, shadow, lightness < 0 ? 0.20f - lightness * 0.22f : 0.14f);
            float k = clampf(lightness, 0, 1) * direct * 0.85f;
            c = rgb(clampi(c.r + (int)((al.r + 40) * sunc.r * k) / 330), clampi(c.g + (int)((al.g + 40) * sunc.g * k) / 330),
                    clampi(c.b + (int)((al.b + 40) * sunc.b * k) / 360));
            C sn = mix(mix(white, shadow, 0.42f), mix(white, sunc, 0.3f * direct), clampf(0.5f + lightness * 0.9f, 0, 1));
            for (j2 = 0; j2 < 9; j2++) {
                float sm = j2 / 8.0f, amount = 0;
                if (m == O_FAR) amount = sm; /* the high peaks are always white */
                else if (m != O_FLOWER && m != O_LAMP) amount = sm * cover;
                C o = mix(c, sn, amount);
                if (m == O_BLOSSOM) o = mix(o, rgb(255, 214, 226), 0.18f * clampf(lightness, 0, 1) * E.day * (1 - cover));
                if (m == O_FLOWER) o = mix(o, sn, cover * 0.95f);
                if (m == O_LAMP) o = sl < -0.5f ? rgb(80, 54, 40) : mix(rgb(96, 112, 140), rgb(255, 208, 110), E.lamp);
                lut[m][i2][j2] = o;
            }
        }

    static unsigned int sky[H];
    int scroll = (int)cloudx, slow = (int)(cloudx * 0.35f);
    int thresh = 160 - (int)(cloud * 68);
    C lit = mix(mix(rgb(70, 82, 130), rgb(255, 255, 255), E.day), sunc, 0.18f + dusk * 0.6f);
    lit = mix(lit, rgb(150, 158, 174), rain * 0.7f);
    C belly = mix(mix(top, low, 0.45f), rgb(150, 160, 196), 0.30f * E.day);
    belly = mix(belly, rgb(214, 120, 140), dusk * 0.45f);
    belly = mix(belly, rgb(70, 76, 96), rain * 0.75f);
    int toward = from > 0 ? 5 : -5;

    for (y = gt; y <= gb; y++) {
        float k = clampf((y - gt) / (wh * 0.62f), 0, 1);
        C s = mix(top, low, k * k * 0.55f + k * 0.45f);
        s = mix(s, mix(low, E.sun, 0.5f), dusk * k * k * 0.5f);
        sky[y] = pack(s.r, s.g, s.b);
        int ny = ((y - gt) * 3 / 4) & 127;
        /* cumulus thin out toward the horizon */
        int fall = y - gt > wh * 0.42f ? (int)((y - gt - wh * 0.42f) * 1.1f) : 0;
        for (x = gl; x <= gr; x++) {
            if (!isglass[y][x]) continue;
            Texel A = va[y][x], B = vb[y][x];
            int mx = vmix[y][x];
            C c = s;
            if (A.m == O_SKY || (mx && B.m == O_SKY)) {
                /* high wisps */
                int w = noise[((y - gt) * 3) & 127][(x / 3 + slow + 200) & 511] - 140;
                if (w > 0) c = mix(c, lit, w * (0.0045f - (y - gt) * 0.000018f));
                /* billowing clouds: bright where the density falls away toward the sun */
                int n = noise[ny][(x * 3 / 4 + scroll) & 511];
                int d = n - thresh - fall;
                if (d > -10) {
                    int n2 = noise[(ny + 122) & 127][(x * 3 / 4 + scroll + toward) & 511];
                    float edge = clampf((d + 10) / 34.0f, 0, 1);
                    C cc = mix(belly, lit, 0.55f + (n - n2) * 0.030f - clampf(d, 0, 90) * 0.0028f);
                    c = mix(c, cc, edge * edge * (3 - 2 * edge) * 0.96f);
                }
            }
            C skyc = c;
            if (A.m != O_SKY && A.m != O_LAKE) {
                c = lut[A.m][A.slope >> 3][(A.snow + 16) >> 5];
                if (A.haze) c = rgb(c.r + (((haze.r - c.r) * A.haze) >> 8), c.g + (((haze.g - c.g) * A.haze) >> 8), c.b + (((haze.b - c.b) * A.haze) >> 8));
            }
            if (mx && B.m != O_LAKE) {
                C o = skyc;
                if (B.m != O_SKY) {
                    o = lut[B.m][B.slope >> 3][(B.snow + 16) >> 5];
                    if (B.haze) o = rgb(o.r + (((haze.r - o.r) * B.haze) >> 8), o.g + (((haze.g - o.g) * B.haze) >> 8), o.b + (((haze.b - o.b) * B.haze) >> 8));
                }
                c = rgb(c.r + (((o.r - c.r) * mx) >> 8), c.g + (((o.g - c.g) * mx) >> 8), c.b + (((o.b - c.b) * mx) >> 8));
            }
            F[y * W + x] = pack(c.r, c.g, c.b);
        }
    }
    /* stars */
    if (day < 0.5f && cloud < 0.8f)
        for (i = 0; i < 130; i++) {
            int sx = gl + (int)(hashf(i, 11) * ww), sy = gt + (int)(hashf(i, 12) * wh * 0.55f);
            float tw = 0.65f + 0.35f * sinf(t_total * (1 + hashf(i, 13) * 2) + i);
            int a = (int)(250 * tw * (1 - day * 2) * (1 - cloud));
            if (omat[sy][sx] != O_SKY) continue;
            gput(sx, sy, rgb(255, 250, 225), a);
            if (i < 14) { gput(sx + 1, sy, rgb(255, 250, 225), a / 2); gput(sx - 1, sy, rgb(255, 250, 225), a / 2);
                          gput(sx, sy + 1, rgb(255, 250, 225), a / 2); gput(sx, sy - 1, rgb(255, 250, 225), a / 2); }
        }
    /* aurora on clear snowy nights */
    if (day < 0.2f && cover > 0.2f && cloud < 0.9f)
        for (x = gl; x <= gr; x += 1) {
            float u = (x - gl) / ww;
            float mid = gt + wh * (0.16f + 0.07f * sinf(u * 7 + t_total * 0.13f));
            float str = (0.45f + 0.55f * vnoise(x * 0.06f + t_total * 0.25f, 5, 0)) * cover * (1 - day * 5) * (1 - cloud * 0.8f);
            for (y = (int)mid - 34; y < (int)mid + 14; y++) {
                if (y < 0 || omat[y][x] != O_SKY) continue;
                float d = y < mid ? 1 - (mid - y) / 34.0f : 1 - (y - mid) / 14.0f;
                gput(x, y, mix(rgb(120, 90, 200), rgb(90, 255, 180), d), (int)(d * d * str * 120));
            }
        }
    /* sun / moon, hidden by the mountains */
    float ox = gr - 20 - p * (ww - 40), oy = gb - wh * 0.48f - sinf(PI * p) * wh * 0.42f;
    int a = (int)(256 * (1 - cloud * 0.92f));
    int sunup = hour >= 6 && hour < 18;
    C body = sunup ? mix(E.sun, rgb(255, 255, 240), 0.6f) : rgb(236, 240, 228);
    float rad = sunup ? 12 : 11;
    for (y = (int)(oy - rad) - 1; y <= (int)(oy + rad) + 1; y++)
        for (x = (int)(ox - rad) - 1; x <= (int)(ox + rad) + 1; x++) {
            if (x < 0 || y < 0 || x >= W || y >= H || omat[y][x] != O_SKY) continue;
            float d = sqrtf((x - ox) * (x - ox) + (y - oy) * (y - oy));
            float cov = clampf(rad - d + 0.5f, 0, 1);
            if (!sunup) {
                float d2 = sqrtf((x - ox + 7) * (x - ox + 7) + (y - oy + 4) * (y - oy + 4));
                cov *= clampf(d2 - rad + 0.8f, 0, 1);
            }
            gput(x, y, body, (int)(cov * a));
        }
    /* lake: mirror of what is above, broken by slow ripples */
    for (y = shore; y <= gb; y++) {
        int d = y - shore;
        for (x = gl; x <= gr; x++) {
            if (!isglass[y][x] || omat[y][x] != O_LAKE) continue;
            int wob = (int)(sinf(y * 0.9f + ripple + x * 0.05f) * (0.15f + gust * 2.6f) * (1 + d * 0.06f)
                          + sinf(y * 2.1f - ripple * 1.7f + x * 0.11f) * gust * 2.0f);
            int my = shore - 1 - d * 5 / 2, mx = x + wob;
            if (my < gt) my = gt;
            if (mx < gl) mx = gl;
            if (mx > gr) mx = gr;
            if (!isglass[my][mx]) my = my > gt + 8 ? my - 7 : gt; /* step over the glazing bar */
            unsigned int o = isglass[my][mx] ? F[my * W + mx] : isglass[my][x] ? F[my * W + x] : sky[my];
            unsigned int o2 = isglass[my + 1][mx] ? F[(my + 1) * W + mx] : o;
            o = ((o >> 1) & 0x7f7f7f) + ((o2 >> 1) & 0x7f7f7f);
            int r = ((o & 255) * 190) >> 8, g = (((o >> 8) & 255) * 200) >> 8, b = ((((o >> 16) & 255) * 216) >> 8) + 8;
            int ice = (int)(cover * 150);
            r += ((white.r * 3 / 4 - r) * ice) >> 8; g += ((white.g * 4 / 5 - g) * ice) >> 8; b += ((white.b * 9 / 10 - b) * ice) >> 8;
            /* glitter under the sun or moon */
            float gd = fabsf(x - ox) / (6 + d * 0.5f);
            if (gd < 1 && sinf(x * 0.7f + y * 2.3f + t_total * 3) > 0.55f) {
                int ga = (int)((1 - gd) * a * (1 - cover) * 0.8f);
                r += ((body.r - r) * ga) >> 8; g += ((body.g - g) * ga) >> 8; b += ((body.b - b) * ga) >> 8;
            }
            /* wind breaks the mirror with bands of light and dark */
            float chop = sinf(x * 0.09f - ripple * 1.3f + vnoise(x * 0.03f, y * 0.4f, 0) * 7) * gust * (1 - cover);
            if (chop > 0.35f) { int w = (int)((chop - 0.35f) * 55); r += w; g += w; b += w + 4; }
            else if (chop < -0.45f) { int w = (int)((-0.45f - chop) * 40); r -= w; g -= w; b -= w / 2; }
            F[y * W + x] = pack(r, g, b);
        }
    }
    /* a small boat drifting */
    if (cover < 0.5f) {
        int bx = gl + (int)(ww * 0.46f + sinf(t_total * 0.05f) * ww * 0.12f), by = shore + (int)(wh * 0.13f + sinf(ripple * 0.9f) * (0.4f + gust * 3));
        C hull = mix(rgb(30, 24, 36), rgb(150, 78, 56), E.day), sail = mix(rgb(70, 82, 120), rgb(255, 244, 226), E.day);
        for (y = 0; y < 4; y++) for (x = -11 + y * 2; x <= 11 - y * 2; x++) gput(bx + x, by + y, hull, 256);
        for (y = 1; y < 18; y++) { for (x = 1; x <= y / 2 + 1; x++) gput(bx + x, by - 18 + y, sail, 256); gput(bx, by - 18 + y, hull, 256); }
        for (y = 4; y < 12; y++) for (x = -6; x <= 6; x++) if ((x + y) & 1) gput(bx + x + (int)(sinf(t_total * 2 + y) * 2), by + y, hull, 120 - y * 8);
    }
    /* chimney smoke */
    for (i = 0; i < 18; i++) {
        float k = fmodf(t_total * 0.09f + i / 18.0f, 1.0f);
        spot(cabin_x + k * k * (6 + gust * 75) + sinf(k * 8 + t_total * 0.7f) * 3, cabin_y - k * (48 - gust * 28), 2 + k * 7,
             mix(rgb(90, 100, 140), rgb(236, 236, 240), E.day), (int)(120 * (1 - k)));
    }
    /* a flock crossing on fine days, fireflies on warm nights */
    if (E.day > 0.3f && rain < 0.1f && snow < 0.1f)
        for (i = 0; i < 6; i++) {
            float bx = gl + fmodf(t_total * 11 + i * 13 + (i % 2) * 7 + 90, ww + 160) - 40;
            float by = gt + wh * 0.17f + (i % 3) * 8 + i * 2 + sinf(t_total * 0.8f + i) * 3;
            int flap = (int)(sinf(t_total * 7 + i * 1.3f) * 3);
            for (x = -5; x <= 5; x++) gput((int)bx + x, (int)by - flap * abs(x) / 5, rgb(48, 52, 74), 230);
        }
    if (day < 0.15f && rain < 0.1f && cover < 0.1f)
        for (i = 0; i < 26; i++) {
            float bx = gl + hashf(i, 91) * ww + sinf(t_total * 0.6f + i) * 9;
            float by = gb - 4 - hashf(i, 92) * wh * 0.28f + sinf(t_total * 0.9f + i * 2) * 6;
            float on = clampf(sinf(t_total * 1.7f + i * 2.6f), 0, 1);
            spot(bx, by, 4, rgb(200, 255, 130), (int)(90 * on));
            spot(bx, by, 1.5f, rgb(250, 255, 200), (int)(256 * on));
        }
    /* a rainbow as the rain clears */
    if (wet > 0.05f && rain < 0.35f && E.day > 0.4f) {
        static const unsigned char bow[6][3] = { {255,90,90}, {255,170,80}, {255,240,110}, {120,230,130}, {100,170,255}, {170,120,240} };
        float cx = gl + ww * 0.52f, cy = gt + wh * 1.02f, r0 = wh * 0.88f;
        int al = (int)(95 * clampf(wet, 0, 1) * (1 - rain * 2.8f) * E.day);
        for (y = gt; y < shore; y++)
            for (x = gl; x <= gr; x++) {
                if (omat[y][x] != O_SKY && omat[y][x] != O_FAR) continue;
                float d = r0 - sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy));
                if (d < 0 || d >= 18) continue;
                int b2 = (int)(d / 3);
                gput(x, y, rgb(bow[b2][0], bow[b2][1], bow[b2][2]), al);
            }
    }
    if (mist > 0.01f) {
        C m = mix(low, rgb(232, 236, 238), 0.55f * day);
        for (y = gt; y <= gb; y++) {
            float v = (y - gt) / wh;
            for (x = gl; x <= gr; x++) {
                int n = noise[(y - gt) % 128][(x * 1 + scroll * 2) & 511];
                gput(x, y, m, (int)(mist * (30 + 150 * v + (n - 128) * 0.7f)));
            }
        }
    }
    if (rain > 0.01f) {
        int n = (int)(rain * 260);
        for (i = 0; i < n; i++) {
            float fx = gl + hashf(i, 21) * ww, fy = gt + fmodf(hashf(i, 22) * wh + t_total * (330 + i % 90), wh);
            int len = 7 + i % 8;
            for (y = 0; y < len; y++) gput((int)(fx + y * (gust * 0.55f)), (int)fy + y, rgb(200, 216, 240), 30 + y * 90 / len);
        }
        for (i = 0; i < 46; i++) { /* drops on the glass */
            float fx = gl + 6 + hashf(i, 31) * (ww - 12);
            float fy = gt + fmodf(hashf(i, 32) * wh + t_total * (i % 4 ? 0.7f : 9 + i % 7), wh);
            spot(fx, fy + 1, 3.0f, rgb(40, 50, 72), (int)(110 * rain));
            spot(fx, fy, 2.6f, mix(low, rgb(255, 255, 255), 0.4f), (int)(190 * rain));
            spot(fx - 1, fy - 1, 1.2f, rgb(255, 255, 255), (int)(230 * rain));
        }
    }
    if (snow > 0.01f) { /* three depths of drifting flakes */
        static const int count[3] = { 240, 110, 34 };
        int l;
        C fc = mix(rgb(196, 208, 240), rgb(255, 255, 255), day);
        for (l = 0; l < 3; l++)
            for (i = 0; i < (int)(count[l] * snow); i++) {
                float spd = 14.0f + l * 17 + hashf(i, 40 + l) * 9;
                float fy = gt + fmodf(hashf(i, 50 + l) * wh + t_total * spd, wh);
                float fx = gl + fmodf(hashf(i, 60 + l) * ww + sinf(t_total * 0.7f + i) * (5 + l * 4) + drift * (0.5f + l * 0.35f) + ww * 4, ww);
                spot(fx, fy, 1.0f + l * 0.95f, fc, 150 + l * 40 - (l == 2) * 50);
            }
    }
    if (cover > 0.01f) { /* snow on the sill and glazing bars, frost in the corners */
        C w = mix(white, rgb(255, 255, 255), 0.25f);
        int muly = (int)(HOR - (MULY - EYE) * FOC / ZB);
        for (x = gl; x <= gr; x++) {
            float u = (x - gl) / ww;
            float side = fabsf(fmodf(u * 2, 1.0f) - 0.5f) * 2; /* deeper against the frame */
            int hs = (int)(cover * (5 + side * side * 15 + vnoise(x * 0.09f, 8, 0) * 6));
            int hm = (int)(cover * (1 + side * side * side * 6 + vnoise(x * 0.2f, 9, 0) * 3));
            for (y = 0; y < hs; y++) gput(x, gb - y, mix(w, belly, (hs - y > 3) ? 0.18f : 0), 250);
            for (y = 0; y < hm; y++) gput(x, muly - 3 - y, w, 245);
        }
        for (y = gt; y <= gb; y++)
            for (x = gl; x <= gr; x++) {
                if (!isglass[y][x]) continue;
                int ex = x - gl < gr - x ? x - gl : gr - x, ey = y - gt < gb - y ? y - gt : gb - y;
                if (ex > 34 || ey > 34) continue;
                float f = 1 - sqrtf((float)(ex * ex + ey * ey)) / 36.0f;
                if (f > 0) gput(x, y, w, (int)(cover * f * (60 + noise[y & 127][(x * 5) & 511])));
            }
    }
    /* Snow clings to the outer top and side rails as well as the sill. */
    {
        float edge_cover = cover;
        if (holiday_active && edge_cover < 0.24f) edge_cover = 0.24f;
        if (edge_cover > 0.01f) {
            C edge_snow = mix(white, rgb(255, 255, 255), 0.35f);
            int depth = (int)(2 + edge_cover * 7);
            for (i = 0; i < depth; i++) {
                int yy = gt - 5 + i;
                if (yy >= 0 && yy < H) {
                    int left = gl - 7 + (int)(vnoise(i * 0.8f, 31, 0) * 3);
                    int right = gr + 4 - (int)(vnoise(i * 0.8f, 32, 0) * 3);
                    gput(left, yy, edge_snow, 235);
                    gput(left + 1, yy, edge_snow, 245);
                    gput(right, yy, edge_snow, 245);
                    gput(right + 1, yy, edge_snow, 235);
                }
            }
            for (y = gt - 5; y <= gt + depth; y++) {
                if (y < 0 || y >= H) continue;
                for (x = gl - 7; x <= gr + 7; x++) {
                    int d = (int)(vnoise(x * 0.12f, y * 0.10f, 0) * depth);
                    if (y <= gt - 5 + d)
                        gput(x, y, edge_snow, 235);
                }
            }
        }
    }
    /* Gentle snowfall drifting across the glass in holiday mode. */
    if (holiday_active) {
        for (i = 0; i < 26; i++) {
            int fx = gl + 5 + (int)(hashf(i, 81) * (gr - gl - 10));
            int fy = gt + 5 + (int)(fmodf(hashf(i, 82) * wh + t_total * (5 + i % 4), wh - 10));
            if (fx >= gl && fx <= gr && fy >= gt && fy <= gb && isglass[fy][fx])
                gput(fx, fy, rgb(248, 250, 255), 125 + (int)(30 * sinf(t_total + i)));
        }
    }
    if (flash > 0.01f)
        for (y = gt; y <= gb; y++)
            for (x = gl; x <= gr; x++) gput(x, y, rgb(228, 234, 255), (int)(flash * 150));
    /* faint reflection across the panes */
    for (y = gt; y <= gb; y++) {
        int c0 = gl + 40 + (gb - y) / 2;
        for (x = c0; x < c0 + 22; x++) gput(x, y, rgb(255, 255, 255), 10);
        for (x = c0 + 30; x < c0 + 37; x++) gput(x, y, rgb(255, 255, 255), 10);
    }
}

/* ---- things in the room ---- */
static C tint(int r, int g, int b) {
    int l = (int)(70 * E.lamp);
    return rgb(clampi(r * (E.amb.r + l) >> 8), clampi(g * (E.amb.g + l * 2 / 3) >> 8), clampi(b * (E.amb.b + l / 6) >> 8));
}
static void leaf(float x, float y, float rx, float ry, int shade, C rim) {
    blob(x, y, rx, ry, tint(54 + shade, 112 + shade * 2, 66 + shade), rim, 256);
}
static void draw_things(void) {
    int i;
    C rim = mix(rgb(0, 0, 0), mix(E.low, E.sun, 0.5f), 0.20f + 0.32f * E.day);
    rim = rgb(rim.r * 2 / 3, rim.g * 2 / 3, rim.b * 2 / 3);
    C no = rgb(0, 0, 0);

    /* floor lamp */
    blob(78, 344, 24, 6, tint(30, 22, 18), no, 130);
    rect(76, 186, 80, 342, tint(120, 96, 70), 256);
    blob(78, 342, 20, 5, tint(128, 100, 74), rim, 256);
    for (i = 0; i < 40; i++) {
        float hw = 17 + i * 0.45f;
        C c = mix(tint(226, 194, 140), rgb(255, 222, 154), E.lamp);
        C edge = mix(tint(180, 148, 108), rgb(230, 164, 96), E.lamp);
        rect(78 - hw, 150 + i, 78 + hw, 151 + i, c, 256);
        rect(78 - hw, 150 + i, 78 - hw + 7, 151 + i, edge, 170);
        rect(78 + hw - 7, 150 + i, 78 + hw, 151 + i, edge, 170);
    }
    rect(60, 150, 96, 153, tint(150, 110, 80), 256);
    rect(43, 188, 113, 191, tint(150, 110, 80), 256);

    /* large potted plant */
    float sw = sinf(sway) * (0.4f + gust * 7) + gust * 4;
    blob(548, 352, 40, 8, tint(30, 22, 18), no, 140);
    for (i = 0; i < 17; i++) {
        float a = i * 2.39996f, rr = 14 + hashf(i, 70) * 24;
        float lx = 546 + cosf(a) * rr + sw * (1 - (i % 3) * 0.3f) + sinf(sway * 2.3f + i) * gust * 2.5f, ly = 270 + sinf(a) * rr * 1.25f;
        int k;
        for (k = 1; k < 5; k++)
            blob(546 + (lx - 546) * k / 5.0f, 312 + (ly - 312) * k / 5.0f, 1.6f, 1.6f, tint(70, 100, 56), no, 256);
        leaf(lx, ly, 9 + hashf(i, 71) * 7, 14 - hashf(i, 72) * 5, (i % 4) * 9, rim);
    }
    for (i = 0; i < 38; i++) rect(526 + i * 0.25f, 312 + i, 567 - i * 0.25f, 313 + i, tint(188 - i, 110 - i, 76 - i / 2), 256);
    blob(546.5f, 312, 25, 5, tint(206, 128, 90), rim, 256);

    /* hanging plant */
    float swing = sinf(sway * 0.8f) * (0.3f + gust * 6) + gust * 3;
    for (i = 0; i < 44; i++) rect(125 + swing * i / 44, i, 126 + swing * i / 44, i + 1, tint(90, 74, 58), 256);
    for (i = 0; i < 16; i++) rect(116 + swing + i / 3, 44 + i, 136 + swing - i / 3, 45 + i, tint(196, 120, 82), 256);
    for (i = 0; i < 34; i++) {
        int strand = i % 4, k = i / 4;
        float hx = 112 + strand * 9 + swing + sinf(sway * 1.3f + k * 0.6f + strand) * k * (0.12f + gust * 0.9f) + gust * k * 1.1f + (hashf(i, 80) - 0.5f) * 6;
        leaf(hx, 46 + k * (8 + strand % 2 * 2), 5, 4, (i % 3) * 10, rim);
    }

    /* cushion and person, seen from behind, wrapped in a knit blanket */
    blob(262, 414, 66, 10, tint(30, 20, 18), no, 120);
    blob(262, 406, 58, 14, tint(84, 108, 136), rim, 256);
    blob(262, 370, 34, 42, tint(214, 164, 70), rim, 256);
    blob(262, 392, 48, 20, tint(214, 164, 70), no, 256);
    for (i = 0; i < 9; i++) { /* knit stripes */
        int y = 344 + i * 7;
        int x, hw = i < 5 ? 17 + i * 3 : 34 + (i - 5) * 3;
        for (x = -hw; x <= hw; x += 4) {
            int dip = ((x + 400) / 4) & 1;
            put(262 + x, y + dip * 2, tint(248, 210, 128), 170);
            put(263 + x, y + dip * 2, tint(248, 210, 128), 120);
        }
    }
    blob(262, 340, 14, 6, tint(178, 130, 54), no, 256); /* collar */
    blob(262, 320, 21, 23, tint(78, 52, 42), rim, 256);
    blob(262, 297, 11, 10, tint(78, 52, 42), rim, 256);
    rect(253, 303, 271, 307, tint(170, 76, 70), 256);

    /* low tray, mug, teapot, steam */
    blob(342, 408, 40, 9, tint(30, 20, 18), no, 110);
    blob(342, 402, 38, 9, tint(150, 104, 68), rim, 256);
    blob(357, 390, 14, 12, tint(92, 132, 140), rim, 256);
    blob(357, 379, 6, 3, tint(92, 132, 140), rim, 256);
    blob(373, 387, 7, 2.5f, tint(92, 132, 140), rim, 256);
    rect(317, 384, 335, 402, tint(236, 232, 218), 256);
    blob(326, 402, 9, 3, tint(214, 208, 194), no, 256);
    blob(336, 392, 5, 7, tint(236, 232, 218), no, 256);
    blob(336, 392, 2.2f, 4, tint(150, 104, 68), no, 256);
    blob(326, 384, 9, 3, tint(136, 88, 54), no, 256);
    for (i = 0; i < 40; i++) {
        float k = fmodf(t_total * 0.2f + i / 40.0f, 1.0f);
        blob(326 + sinf(k * 7 + t_total + i % 2 * 3) * (3 + gust * 8) * k + gust * k * k * 40, 380 - k * (58 - gust * 18), 2 + k * 5, 2 + k * 5,
             rgb(240, 240, 236), no, (int)(30 * (1 - k)));
    }

    /* Living cat: autonomous daily routine plus gentle care interactions. */
    {
        float phase = fmodf(t_total, 180.0f);
        float cx = 428.0f, cy = 378.0f, bob = sinf(t_total * 1.7f) * 1.2f;
        int pose = 0; /* 0 sleep, 1 stretch, 2 walk, 3 groom, 4 watch */
        if (cat_care_timer > 0.0f) {
            pose = cat_care_action == 1 ? 5 : cat_care_action == 2 ? 6 : 2;
            cx = cat_care_action == 1 ? 468.0f : cat_care_action == 2 ? 500.0f : 450.0f;
            cy = 378.0f;
        } else if (phase < 42.0f) pose = 0;
        else if (phase < 52.0f) pose = 1;
        else if (phase < 92.0f) { pose = 2; cx = 428.0f + (phase - 52.0f) * 2.1f; }
        else if (phase < 120.0f) { pose = 3; cx = 512.0f; }
        else if (phase < 154.0f) { pose = 4; cx = 548.0f; cy = 315.0f; }
        else { pose = 2; cx = 548.0f - (phase - 154.0f) * 2.0f; }
        /* Food and water stations are always visible; filled bowls change after care. */
        blob(468, 411, 13, 4, tint(30, 20, 18), no, 110);
        blob(468, 408, 11, 4, tint(176, 116, 72), rim, 256);
        blob(468, 406, 8, 2, cat_food_done ? tint(150, 112, 78) : tint(220, 178, 102), no, 240);
        blob(500, 411, 13, 4, tint(30, 20, 18), no, 110);
        blob(500, 408, 11, 4, tint(132, 164, 174), rim, 256);
        blob(500, 406, 7, 2, cat_water_done ? tint(86, 112, 118) : rgb(164, 214, 232), no, 240);

        C fur = tint(232, 158, 82), dk = tint(176, 102, 50), cream = tint(246, 228, 200);
        float tail = sinf(t_total * 1.2f) * 7.0f;
        blob(cx, cy + 16, 43, 8, tint(30, 20, 18), no, 110);
        if (pose == 0 || pose == 3 || pose == 5 || pose == 6) {
            float breathe = sinf(t_total * 1.6f) * 1.3f;
            blob(cx + 4, cy, 39, 22 + breathe, fur, rim, 256);
            blob(cx - 28, cy + 2, 18, 15, fur, rim, 256);
            for (i = -1; i <= 2; i++) blob(cx - 8 + i * 12, cy - 17 - breathe, 3, 8, dk, no, 210);
            for (i = 0; i < 10; i++) {
                rect(cx - 43 + i * 0.5f, cy - 19 + i, cx - 42 + i * 1.3f, cy - 18 + i, i < 4 ? dk : fur, 256);
                rect(cx - 15 - i * 1.3f, cy - 19 + i, cx - 14 - i * 0.5f, cy - 18 + i, i < 4 ? dk : fur, 256);
            }
            blob(cx - 29, cy + 10, 9, 6, cream, no, 256);
            if (pose == 0) {
                for (i = -5; i <= 5; i++) {
                    put(cx - 37 + i, cy + 1 - i * i / 12, tint(70, 36, 26), 256);
                    put(cx - 19 + i, cy + 1 - i * i / 12, tint(70, 36, 26), 256);
                }
            } else {
                blob(cx - 38, cy + 1, 2.2f, 2.2f, rgb(120, 190, 112), no, 256);
                blob(cx - 20, cy + 1, 2.2f, 2.2f, rgb(120, 190, 112), no, 256);
            }
            blob(cx - 29, cy + 7, 2.4f, 1.8f, tint(190, 90, 90), no, 256);
            for (i = 0; i < 38; i++) {
                float k = i / 37.0f;
                blob(cx + 42 - k * 48, cy + 10 + sinf(k * PI) * 8 + tail * k, 5.5f - k, 5 - k,
                     (i / 6) % 2 ? dk : fur, no, 256);
            }
            if (pose == 5) { /* eating */ blob(cx - 30, cy + 10, 4, 3, tint(190, 90, 90), no, 256); }
            if (pose == 6) { /* drinking */ blob(cx - 30, cy + 13, 3, 2, rgb(164, 214, 232), no, 256); }
        } else {
            float step = pose == 2 ? sinf(t_total * 8.0f) * 5.0f : 0;
            blob(cx, cy - 2 + bob, 22, 28, fur, rim, 256);
            blob(cx - 13, cy - 26 + bob, 16, 16, fur, rim, 256);
            blob(cx - 24, cy - 39 + bob, 6, 10, dk, no, 256);
            blob(cx - 4, cy - 40 + bob, 6, 10, dk, no, 256);
            blob(cx - 18, cy - 27 + bob, 2, 2, rgb(120, 190, 112), no, 256);
            blob(cx - 7, cy - 27 + bob, 2, 2, rgb(120, 190, 112), no, 256);
            blob(cx - 12, cy - 21 + bob, 2, 1.8f, tint(190, 90, 90), no, 256);
            limb(cx - 10, cy + 17, cx - 12 + step, cy + 28, 4, 3);
            limb(cx + 8, cy + 17, cx + 10 - step, cy + 28, 4, 3);
            for (i = 0; i < 24; i++) {
                float k = i / 23.0f;
                blob(cx + 17 + k * 27, cy + 3 + sinf(k * PI) * 9 + tail * k, 5 - k * 2, 4 - k * 2,
                     (i / 5) % 2 ? dk : fur, no, 256);
            }
        }
        /* Small task markers: food and water glow when the player has cared for them. */
        if (cat_food_done) blob(468, 397, 3, 3, rgb(128, 218, 132), no, 256);
        if (cat_water_done) blob(500, 397, 3, 3, rgb(128, 218, 132), no, 256);
    }

    /* string lights along the curtain rod */
    for (i = 0; i < 22; i++) {
        float x = 128 + i * 18.3f;
        float y = 54 + fabsf(sinf(i * PI / 4.2f)) * 12;
        float tw = 0.8f + 0.2f * sinf(t_total * 1.1f + i * 1.7f);
        rect(x, y - 3, x + 2, y, tint(70, 56, 44), 256);
        C bulb = holiday_active
            ? (i % 3 == 0 ? rgb(255, 76, 68) : i % 3 == 1 ? rgb(92, 218, 132) : rgb(255, 220, 126))
            : mix(tint(210, 190, 150), rgb(255, 224, 150), (0.25f + 0.75f * E.lamp) * tw);
        if (holiday_active) {
            blob(x - 3, y - 4, 4.0f, 2.0f, tint(42, 112, 64), no, 230);
            blob(x + 5, y - 4, 4.0f, 2.0f, tint(42, 112, 64), no, 230);
        }
        blob(x + 1, y + 2, 2.6f, 3.2f, bulb, no, 256);
    }

    if (holiday_active) {
        /* Compact Christmas tree in the left corner. */
        rect(176, 336, 184, 360, tint(112, 72, 45), 256);
        for (i = 0; i < 76; i++) {
            float q = i / 75.0f;
            float hw = 4.0f + q * 39.0f;
            int yy = 214 + (int)(q * 122.0f);
            C green = mix(rgb(38, 118, 76), rgb(18, 70, 48), q * 0.65f);
            rect(180 - hw, yy, 180 + hw, yy + 2, tint(green.r, green.g, green.b), 256);
        }
        for (i = 0; i < 9; i++) {
            float q = (i + 1) / 10.0f;
            float hw = 4.0f + q * 36.0f;
            int yy = 214 + (int)(q * 122.0f);
            blob(180, yy + 2, hw * 0.88f, 1.8f, rgb(238, 246, 250), no, 210);
        }
        blob(180, 205, 5, 5, rgb(255, 218, 112), no, 256);
        rect(179, 196, 181, 214, rgb(255, 226, 142), 230);
        rect(171, 204, 189, 206, rgb(255, 226, 142), 230);
        blob(166, 266, 3.4f, 3.4f, rgb(226, 58, 62), no, 256);
        blob(194, 282, 3.4f, 3.4f, rgb(255, 210, 92), no, 256);
        blob(174, 311, 3.4f, 3.4f, rgb(80, 164, 224), no, 256);
        blob(202, 323, 3.4f, 3.4f, rgb(226, 58, 62), no, 256);

        /* Wreath and stockings on the wall beside the window. */
        for (i = 0; i < 20; i++) {
            float a = i * 6.2831853f / 20.0f;
            blob(558 + cosf(a) * 15, 126 + sinf(a) * 15, 5.2f, 5.2f,
                 tint(28, 108 + (i % 3) * 8, 58), no, 245);
        }
        blob(558, 126, 5, 5, rgb(180, 42, 48), no, 256);
        blob(565, 120, 3, 3, rgb(230, 190, 88), no, 256);
        rect(504, 204, 519, 228, tint(170, 52, 54), 256);
        blob(511, 230, 7, 7, tint(170, 52, 54), no, 256);
        rect(501, 201, 522, 206, rgb(238, 226, 204), 256);
        rect(531, 204, 546, 228, tint(42, 112, 70), 256);
        blob(538, 230, 7, 7, tint(42, 112, 70), no, 256);
        rect(528, 201, 549, 206, rgb(238, 226, 204), 256);

        /* Wrapped gifts beside the tree. */
        rect(130, 337, 151, 355, rgb(178, 52, 58), 256);
        rect(139, 337, 142, 355, rgb(244, 214, 128), 256);
        rect(126, 334, 155, 339, rgb(226, 190, 104), 256);
        rect(205, 340, 226, 356, rgb(54, 112, 78), 256);
        rect(214, 340, 217, 356, rgb(244, 214, 128), 256);
        rect(201, 337, 230, 342, rgb(226, 190, 104), 256);
    }
}

/* ---- glows (additive) ---- */
static Glow glows[MAX_GLOW];
static int nglow = 0;
static void tri(float x0, float y0, C a, float x1, float y1, C b, float x2, float y2, C c) {
    if (nglow >= MAX_GLOW) return;
    Glow *g = &glows[nglow++];
    g->x[0] = x0; g->y[0] = y0; g->r[0] = a.r; g->g[0] = a.g; g->b[0] = a.b;
    g->x[1] = x1; g->y[1] = y1; g->r[1] = b.r; g->g[1] = b.g; g->b[1] = b.b;
    g->x[2] = x2; g->y[2] = y2; g->r[2] = c.r; g->g[2] = c.g; g->b[2] = c.b;
}
static void halo(float cx, float cy, float rx, float ry, C c, int seg) {
    int i;
    C z = rgb(0, 0, 0);
    for (i = 0; i < seg; i++) {
        float a = i * 2 * PI / seg, b = (i + 1) * 2 * PI / seg;
        tri(cx, cy, c, cx + cosf(a) * rx, cy + sinf(a) * ry, z, cx + cosf(b) * rx, cy + sinf(b) * ry, z);
    }
}
static C scale(C c, float k) { return rgb(clampi((int)(c.r * k)), clampi((int)(c.g * k)), clampi((int)(c.b * k))); }
static void beam(float wx0, float wx1, float wy, float sx, float sy, float sz, C c) {
    /* a shaft from a window edge down to where it meets the floor */
    float wX[2] = { wx0, wx1 }, ax[2], ay[2], bx[2], by[2];
    int i;
    for (i = 0; i < 2; i++) {
        float t = wy / sy, z = ZB - sz * t, x = wX[i] - sx * t;
        if (z < 1.6f) { t = (ZB - 1.6f) / sz; z = 1.6f; x = wX[i] - sx * t; }
        ax[i] = W / 2 + wX[i] * FOC / ZB; ay[i] = HOR - (wy - EYE) * FOC / ZB;
        bx[i] = W / 2 + x * FOC / z;      by[i] = HOR - (wy - sy * t - EYE) * FOC / z;
    }
    C z = rgb(0, 0, 0), mid = scale(c, 0.55f);
    tri(ax[0], ay[0], c, ax[1], ay[1], c, bx[1], by[1], z);
    tri(ax[0], ay[0], c, bx[1], by[1], z, bx[0], by[0], z);
    tri(ax[0], ay[0], mid, (ax[1] + bx[1]) / 2, (ay[1] + by[1]) / 2, mid, bx[0], by[0], z);
}
static void build_glows(void) {
    int i;
    nglow = 0;
    float sx, sy, sz;
    sun_dir(&sx, &sy, &sz);
    if (E.strength > 0.05f && hour > 6.05f && hour < 17.95f) {
        float edge = clampf((hour - 6) * 1.5f, 0, 1) * clampf((18 - hour) * 1.5f, 0, 1);
        C c = scale(E.sun, (0.07f + 0.02f * sinf(t_total * 0.5f)) * E.strength * edge);
        beam(-WX + 0.05f, -0.1f, WY1 - 0.1f, sx, sy, sz, c);
        beam(0.1f, WX - 0.05f, WY1 - 0.1f, sx, sy, sz, c);
        beam(-WX + 0.05f, -0.1f, MULY - 0.1f, sx, sy, sz, scale(c, 0.7f));
        beam(0.1f, WX - 0.05f, MULY - 0.1f, sx, sy, sz, scale(c, 0.7f));
    }
    if (E.day > 0.1f) halo(W / 2, (GT + GB) / 2, 250, 160, scale(E.low, 0.07f * E.day), 16);
    halo(78, 172, 74, 60, scale(rgb(255, 176, 90), 0.34f * E.lamp), 14);
    for (i = 0; i < 22; i++) {
        float tw = 0.8f + 0.2f * sinf(t_total * 1.1f + i * 1.7f);
        halo(129 + i * 18.3f, 56 + fabsf(sinf(i * PI / 4.2f)) * 12, 10, 10, scale(rgb(255, 190, 100), 0.4f * E.lamp * tw), 6);
    }
}
int scene_glows(const Glow **list) { *list = glows; return nglow; }

static const unsigned short glyph[11] = {
    0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF, 0x0410
};
static void digit(int x, int y, int d, C c, int a) {
    int i;
    for (i = 0; i < 15; i++)
        if (glyph[d] & (1 << (14 - i))) rect(x + (i % 3) * 4, y + (i / 3) * 4, x + (i % 3) * 4 + 4, y + (i / 3) * 4 + 4, c, a);
}

void scene_render(unsigned int *fb) {
    int i;
    F = fb;
    environment();
    light_rows(32);
    memcpy(fb, litbuf[front], sizeof(litbuf[0]));
    draw_window();
    draw_things();

    /* dust drifting in the sunlight */
    float sx, sy, sz;
    sun_dir(&sx, &sy, &sz);
    if (E.strength > 0.05f && hour > 6 && hour < 18)
        for (i = 0; i < 220; i++) {
            float X = -2.2f + fmodf(i * 0.737f + t_total * 0.012f * (1 + i % 3), 4.4f);
            float Y = 0.1f + fmodf(i * 0.419f + sinf(t_total * 0.2f + i) * 0.08f + 3.0f, 1.8f);
            float Z = 1.9f + fmodf(i * 0.293f, 1.9f);
            float v = window_light(X, Y, Z, sx, sy, sz);
            if (v > 0.05f) {
                int px = (int)(W / 2 + X * FOC / Z), py = (int)(HOR - (Y - EYE) * FOC / Z);
                int a = (int)(v * E.strength * (130 + 90 * sinf(t_total + i)));
                put(px, py, rgb(255, 238, 190), a);
                if (i % 5 == 0) { put(px + 1, py, rgb(255, 238, 190), a / 2); put(px, py + 1, rgb(255, 238, 190), a / 2); }
            }
        }
    build_glows();

    if (show_clock) {
        int hh = (int)hour, mm = (int)((hour - hh) * 60) / 10 * 10;
        C c = rgb(255, 244, 220);
        digit(24, 24, hh / 10, c, 180); digit(40, 24, hh % 10, c, 180); digit(52, 24, 10, c, 180);
        digit(64, 24, mm / 10, c, 180); digit(80, 24, mm % 10, c, 180);
    }
}

/* ---- weather ---- */
static const float tg_cloud[NWEATHER] = { 0.16f, 0.7f, 0.86f, 1.0f, 0.35f, 0.62f };
static const float tg_rain[NWEATHER]  = { 0, 0, 0.65f, 1.0f, 0, 0 };
static const float tg_mist[NWEATHER]  = { 0, 0, 0.15f, 0.25f, 0.9f, 0.12f };
static const float tg_snow[NWEATHER]  = { 0, 0, 0, 0, 0, 1.0f };
static const float tg_wind[NWEATHER]  = { 0.18f, 0.40f, 0.55f, 1.0f, 0.04f, 0.32f };

static void next_weather_auto(void) {
    static const unsigned char nx[NWEATHER][4] = {
        { CLOUDY, CLOUDY, SNOW, MIST }, { CLEAR, RAIN, SNOW, CLEAR }, { CLOUDY, STORM, CLOUDY, CLEAR },
        { RAIN, RAIN, CLOUDY, RAIN }, { CLEAR, CLEAR, CLOUDY, SNOW }, { CLEAR, CLOUDY, CLEAR, SNOW } };
    weather = nx[weather][rnd() & 3];
    hold = 50 + frnd() * 70;
}
void scene_next_weather(void) { weather = (weather + 1) % NWEATHER; hold = 90; }
void scene_skip(float h) { hour = fmodf(hour + h + 24, 24); }
void scene_speed(int d) { speed += d; if (speed < 0) speed = 0; if (speed > 3) speed = 3; }
void scene_toggle_clock(void) { show_clock = !show_clock; }
void scene_cat_interact(void) {
    if (!cat_food_done) { cat_food_done = 1; cat_care_action = 1; }
    else if (!cat_water_done) { cat_water_done = 1; cat_care_action = 2; }
    else { cat_food_done = 0; cat_water_done = 0; cat_care_action = 3; }
    cat_care_timer = 7.0f;
}

void scene_update(float dt) {
    t_total += dt;
    if (cat_care_timer > 0.0f) cat_care_timer = fmaxf(0.0f, cat_care_timer - dt);
    hour = fmodf(hour + dt * speeds[speed], 24);
    float k = clampf(dt * 0.22f, 0, 1);
    cloud += (tg_cloud[weather] - cloud) * k;
    rain += (tg_rain[weather] - rain) * k;
    mist += (tg_mist[weather] - mist) * k;
    snow += (tg_snow[weather] - snow) * k;
    /* snow settles over about half a minute and melts more slowly */
    cover = clampf(cover + (weather == SNOW ? dt / 30 : -dt / (rain > 0.3f ? 15 : 60)), 0, 1);
    wind += (tg_wind[weather] - wind) * k;
    gust = clampf(wind * (0.45f + 1.1f * vnoise(t_total * 0.45f, 40, 0)), 0, 1.2f);
    sway += dt * (0.5f + wind * 2.6f);
    ripple += dt * (0.7f + gust * 4.5f);
    drift += dt * gust * 70;
    cloudx = fmodf(cloudx + dt * (1.5f + wind * 18 + gust * 8), 10240.0f);
    wet = clampf(wet + (rain > 0.4f ? dt / 8 : -dt / 40), 0, 1.6f);
    hold -= dt;
    if (hold <= 0) next_weather_auto();
    flash = flash > 0.01f ? flash * 0.86f : 0;
    if (weather == STORM && rnd() % 600 == 0) { flash = 1; thunder = -1.2f; }
    if (thunder < 0) { thunder += dt; if (thunder >= 0) thunder = 1; }
    else thunder *= 1 - dt * 0.7f;
}

static void relight(void) {
    environment();
    lit_row = 0;
    light_rows(H);
}
void scene_set(float h, int w) {
    /* Reject invalid preview inputs before indexing weather tables. */
    if (w < 0 || w >= NWEATHER) w = CLEAR;
    if (!(h >= 0.0f && h < 24.0f)) h = 7.0f;
    hour = h; weather = w; cloud = tg_cloud[w]; rain = tg_rain[w]; mist = tg_mist[w]; snow = tg_snow[w];
    wind = gust = tg_wind[w];
    cover = w == SNOW ? 1 : 0;
    wet = 0;
    hold = 1e9f;
    relight();
}

/* ---- all sound is synthesised: rain, thunder, birds, crickets, a soft pad ---- */
void scene_audio(short *out, int n) {
    static float lp = 0, lp2 = 0, brown = 0, ph[3], bph = 0, cph = 0;
    static int bird = 0, bt = 0;
    static float bfreq = 2600;
    static unsigned int clk = 0;
    static const float chord[4][3] = { { 196.0f, 246.9f, 293.7f }, { 174.6f, 220.0f, 261.6f },
                                       { 164.8f, 196.0f, 246.9f }, { 130.8f, 196.0f, 261.6f } };
    int i, j;
    int isday = hour > 5.8f && hour < 18, night = hour > 19 || hour < 4.8f;
    for (i = 0; i < n; i++, clk++) {
        float white = audio_frnd() * 2 - 1;
        lp += (white - lp) * 0.28f;
        lp2 += (white - lp2) * 0.02f;
        brown = brown * 0.995f + white * 0.04f;
        /* wind: louder and brighter as it rises, muffled by snow */
        static float g = 0.2f, w1 = 0, w2 = 0, q1 = 0, q2 = 0;
        g += (gust - g) * 0.0002f;
        float cut = 0.012f + g * g * 0.07f * (1 - snow * 0.5f);
        w1 += (white - w1) * cut;
        w2 += (w1 - w2) * cut;
        float howl = clampf(g - 0.5f, 0, 0.7f); /* whistling round the eaves */
        float f = 0.09f + g * 0.09f;
        q1 += f * q2;
        q2 += f * (white * 0.02f - q1 - q2 * 0.035f);
        float s = w2 * (1200 + g * g * 18000) / (0.35f + cut * 12) + q1 * howl * howl * 9000 + lp * rain * 2600 + lp2 * 500 + brown * (thunder > 0 ? thunder : 0) * 4200;
        if (rain > 0.1f && (audio_rnd() & 1023) == 0) s += white * 2500 * rain;
        /* slow pad chords, fading in and out every 9 seconds */
        unsigned int len = RATE * 9, pos = clk % len;
        const float *c = chord[(clk / len) & 3];
        float env = sinf(PI * pos / len);
        for (j = 0; j < 3; j++) { ph[j] += c[j] / RATE; if (ph[j] >= 1) ph[j] -= 1; s += sinf(2 * PI * ph[j]) * env * 620; }
        /* birds by day */
        if (bird <= 0 && isday && rain < 0.1f && snow < 0.1f && audio_rnd() % (RATE * 4) == 0) { bird = 3 + audio_rnd() % 4; bt = 0; bfreq = 2300 + audio_frnd() * 1400; }
        if (bird > 0) {
            float u = bt / (RATE * 0.09f);
            if (u < 1) { bph += bfreq * (1 + 0.3f * u) / RATE; if (bph >= 1) bph -= 1; s += sinf(2 * PI * bph) * sinf(PI * u) * 1500; }
            if (++bt > (int)(RATE * 0.16f)) { bt = 0; bird--; }
        }
        /* crickets by night */
        if (night && rain < 0.2f && cover < 0.2f) {
            unsigned int q = clk % (RATE * 6 / 5);
            if (q < RATE / 3 && (q / (RATE / 30)) % 2 == 0) {
                cph += 4300.0f / RATE; if (cph >= 1) cph -= 1;
                s += sinf(2 * PI * cph) * 420;
            }
        }
        out[i] = (short)(s > 30000 ? 30000 : s < -30000 ? -30000 : s);
    }
}

void scene_init(void) {
    memset(isglass, 0, sizeof(isglass));
    build_room();
    build_view();
    scene_set(hour, weather);
    hold = 60;
}
