/* Sunroom: a quiet room, a window, and a day going by. */
#include <math.h>
#include <string.h>
#include "scene.h"

#define PI 3.14159265f
#define FOC 420.0f
#define HOR 192
#define EYE 1.25f
#define ZB 4.0f
#define XS 2.5f
#define WX 1.25f
#define WY0 0.68f
#define WY1 2.28f
#define MULY 1.62f
/* window rectangle on screen */
#define GL ((int)(W / 2 - WX * FOC / ZB))
#define GR ((int)(W / 2 + WX * FOC / ZB))
#define GT ((int)(HOR - (WY1 - EYE) * FOC / ZB))
#define GB ((int)(HOR - (WY0 - EYE) * FOC / ZB))

typedef struct { int r, g, b; } C;
enum { O_SKY, O_FAR, O_MID, O_LAKE, O_SHORE, O_PINE };

static float hour = 7.0f, t_total = 0;
static int speed = 1, show_clock = 1;
static const float speeds[4] = { 0.0f, 0.05f, 0.2f, 1.0f };
static int weather = CLEAR;
static float cloud = 0.1f, rain = 0, mist = 0, snow = 0, cover = 0;
static float hold = 60, flash = 0, thunder = 0, cloudx = 0;
static unsigned int seed = 12345;

static unsigned char base[H][W][3];
static unsigned char isglass[H][W], kind[H][W]; /* kind: 0 wall, 1 floor, 2 side, 3 frame/cloth */
static unsigned char glowmap[H][W];
static unsigned char omat[H][W], oshade[H][W], osnow[H][W];
static unsigned char noise[128][512];
static unsigned int litbuf[2][H][W];
static int front = 0, lit_row = 0;

static unsigned int rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static float frnd(void) { return (rnd() & 0xffff) / 65535.0f; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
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
                if (ax > WX + 0.34f - w - 0.04f && ax < WX + 0.40f && Y > 0.30f && Y < 2.46f) {
                    float fold = sinf((ax - WX) / w * 17.0f);
                    c = rgb(200 + (int)(fold * 30), 172 + (int)(fold * 29), 138 + (int)(fold * 25));
                    if (fabsf(Y - 1.1f) < 0.035f) c = rgb(150, 82, 66);
                    isglass[y][x] = 0; kind[y][x] = 3; ao = 1;
                }
                if (ax < WX + 0.52f && Y > 2.44f && Y < 2.49f) { c = Y > 2.47f ? rgb(150, 112, 80) : rgb(86, 62, 44); kind[y][x] = 3; ao = 1; }
                /* shelf with books, and a small picture */
                if (X > 1.82f && X < 2.44f) {
                    if (Y > 1.66f && Y < 1.71f) { c = rgb(140, 96, 62); kind[y][x] = 3; }
                    if (Y > 1.62f && Y <= 1.66f) ao *= 0.7f;
                    int b = (int)((X - 1.86f) / 0.055f);
                    if (b >= 0 && b < 9 && Y >= 1.71f && Y < 1.92f + 0.12f * hashf(b, 9) && fmodf(X - 1.86f, 0.055f) > 0.008f) {
                        static const unsigned char bk[5][3] = { {160,70,62}, {72,104,122}, {198,164,96}, {92,122,86}, {214,204,184} };
                        int k = (int)(hashf(b, 4) * 4.99f);
                        c = rgb(bk[k][0], bk[k][1], bk[k][2]);
                        if (fabsf(Y - 1.86f) < 0.008f) c = rgb(232, 214, 160);
                        kind[y][x] = 3;
                    }
                }
                if (X > -2.35f && X < -1.78f && Y > 1.62f && Y < 2.12f) {
                    c = rgb(120, 82, 54);
                    if (X > -2.31f && X < -1.82f && Y > 1.66f && Y < 2.08f) {
                        c = mix(rgb(244, 190, 150), rgb(150, 180, 200), (Y - 1.66f) * 2.4f);
                        float d = (X + 1.96f) * (X + 1.96f) + (Y - 1.93f) * (Y - 1.93f);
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

/* the view: snow-capped mountains, a lake, a pine shore */
static void pine(int cx, int foot, int h) {
    int x, y;
    for (y = foot - h; y <= foot; y++) {
        float k = (float)(y - (foot - h)) / h;
        float tier = fmodf(k * 4.0f, 1.0f);
        int hw = (int)(h * 0.26f * (k * 0.75f + tier * 0.35f)) + 1;
        for (x = cx - hw; x <= cx + hw; x++) {
            if (x < 0 || x >= W || y < 0 || y >= H) continue;
            omat[y][x] = O_PINE;
            oshade[y][x] = (unsigned char)(x < cx ? 150 + hashf(x, y) * 50 : 90 + hashf(x, y) * 40);
            osnow[y][x] = (unsigned char)(clampf((tier - 0.35f) * 2.2f + hashf(x / 2, y) * 0.5f - 0.2f, 0, 1) * 255);
        }
    }
}
static void build_view(void) {
    int x, y, i;
    int gl = GL, gr = GR, gt = GT, gb = GB, hgt = gb - gt;
    int shore = gb - hgt * 24 / 100; /* lake's far edge */
    for (x = gl; x <= gr; x++) {
        float fx = (x - gl) / (float)(gr - gl);
        float far = shore - hgt * (0.20f + 0.30f * expf(-(fx - 0.30f) * (fx - 0.30f) * 22) + 0.17f * expf(-(fx - 0.82f) * (fx - 0.82f) * 40))
                    + (vnoise(x * 0.07f, 1, 0) - 0.5f) * 14 + (vnoise(x * 0.25f, 2, 0) - 0.5f) * 4;
        float mid = shore - hgt * (0.07f + 0.13f * vnoise(x * 0.022f, 7, 0)) + (vnoise(x * 0.3f, 3, 0) - 0.5f) * 5;
        for (y = gt; y <= gb; y++) {
            omat[y][x] = O_SKY; oshade[y][x] = 0; osnow[y][x] = 0;
            if (y >= far) {
                float ridge = vnoise((x + (y - far) * 0.7f) * 0.09f, y * 0.02f, 0);
                omat[y][x] = O_FAR;
                oshade[y][x] = (unsigned char)(90 + ridge * 160);
                float cap = far + hgt * 0.13f + (ridge - 0.5f) * 30;
                osnow[y][x] = y < cap ? 255 : (unsigned char)(clampf(1 - (y - cap) / 30.0f, 0, 1) * 180);
            }
            if (y >= mid) {
                omat[y][x] = O_MID;
                oshade[y][x] = (unsigned char)(110 + vnoise(x * 0.35f, y * 0.2f, 0) * 110);
                osnow[y][x] = (unsigned char)(60 + vnoise(x * 0.12f, y * 0.18f, 0) * 195);
            }
            if (y >= shore) { omat[y][x] = O_LAKE; oshade[y][x] = 0; osnow[y][x] = 0; }
            float land = gb - hgt * (0.02f + 0.12f * expf(-fx * fx * 10) + 0.10f * expf(-(fx - 1) * (fx - 1) * 14));
            if (y >= land) {
                omat[y][x] = O_SHORE;
                oshade[y][x] = (unsigned char)(120 + hashf(x, y) * 60 - (y - land));
                osnow[y][x] = 255;
            }
        }
    }
    for (i = 0; i < 26; i++) { /* distant treeline */
        int px = gl + 4 + i * (gr - gl) / 26 + (int)(hashf(i, 1) * 8);
        if (hashf(i, 2) > 0.3f) pine(px, shore, 7 + (int)(hashf(i, 3) * 9));
    }
    pine(gr - 30, gb - 8, 100); pine(gr - 56, gb - 5, 66); pine(gr - 10, gb - 6, 74);
    pine(gl + 18, gb - 10, 58); pine(gl + 36, gb - 4, 40);
    for (y = 0; y < 128; y++)
        for (x = 0; x < 512; x++) {
            float v = vnoise(x / 64.0f, y / 24.0f, 8) * 0.55f + vnoise(x / 32.0f, y / 12.0f, 16) * 0.28f
                    + vnoise(x / 8.0f, y / 5.0f, 64) * 0.17f;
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
    int shore = gb - (int)wh * 24 / 100;
    C top = E.top, low = E.low;
    C lit = mix(mix(low, rgb(255, 255, 255), 0.35f + 0.4f * day), rgb(116, 124, 140), rain * 0.8f);
    C dim = mix(mix(top, low, 0.6f), rgb(70, 76, 96), rain * 0.7f);
    C white = mix(rgb(112, 128, 178), rgb(244, 248, 255), day);
    white = mix(white, E.sun, E.strength * clampf(1 - fabsf(sinf(PI * (hour - 6) / 12)), 0, 1) * 0.5f);
    C farc = mix(mix(rgb(20, 30, 62), rgb(92, 122, 156), day), low, 0.30f);
    C midc = mix(mix(rgb(12, 22, 44), rgb(62, 108, 92), day), low, 0.14f);
    C pinec = mix(rgb(10, 22, 34), rgb(46, 92, 62), day);
    C shorec = mix(rgb(14, 24, 30), rgb(104, 140, 76), day);
    int thresh = 300 - (int)(cloud * 215);
    int scroll = (int)cloudx;
    static unsigned int sky[H];

    for (y = gt; y <= gb; y++) {
        float k = clampf((y - gt) / (wh * 0.62f), 0, 1);
        C s = mix(top, low, k * k * 0.5f + k * 0.5f);
        sky[y] = pack(s.r, s.g, s.b);
        for (x = gl; x <= gr; x++) {
            if (!isglass[y][x]) continue;
            C c = s;
            int m = omat[y][x], sh = oshade[y][x];
            if (m == O_SKY) {
                int n = noise[(y - gt) % 128][(x + scroll) & 511];
                int a = (n - thresh + 60) * 3;
                if (a > 0) {
                    int n2 = noise[(y - gt + 7) % 128][(x + scroll) & 511];
                    C cc = mix(dim, lit, 0.5f + (n - n2) * 0.035f);
                    c = mix(s, cc, (a > 230 ? 230 : a) / 256.0f);
                }
            } else if (m != O_LAKE) {
                C mc = m == O_FAR ? farc : m == O_MID ? midc : m == O_PINE ? pinec : shorec;
                int k2 = 128 + sh;
                c = rgb((mc.r * k2) >> 8, (mc.g * k2) >> 8, (mc.b * k2) >> 8);
                float base_snow = m == O_FAR ? 1.0f : 0.0f; /* the peaks always keep some */
                float amount = base_snow > cover ? base_snow : cover;
                int sa = (int)(osnow[y][x] * amount);
                if (sa > 0) {
                    int shd = 150 + sh * 2 / 3;
                    C w = rgb((white.r * shd) >> 8, (white.g * shd) >> 8, (white.b * shd) >> 8);
                    c = mix(c, w, sa / 255.0f);
                }
                if (m == O_FAR) c = mix(c, low, clampf((y - (shore - wh * 0.25f)) / (wh * 0.3f), 0, 0.45f));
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
    float p = (hour >= 6 && hour < 18) ? (hour - 6) / 12 : fmodf(hour + 6, 24) / 12;
    float ox = gr - 20 - p * (ww - 40), oy = gb - wh * 0.45f - sinf(PI * p) * wh * 0.42f;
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
            int wob = (int)(sinf(y * 0.9f + t_total * 1.6f + x * 0.05f) * (1 + d * 0.06f) * (1 + rain));
            int my = shore - 1 - d * 2, mx = x + wob;
            if (my < gt) my = gt;
            if (mx < gl) mx = gl;
            if (mx > gr) mx = gr;
            unsigned int o = isglass[my][mx] ? F[my * W + mx] : sky[my];
            int r = ((o & 255) * 190) >> 8, g = (((o >> 8) & 255) * 200) >> 8, b = ((((o >> 16) & 255) * 216) >> 8) + 8;
            int ice = (int)(cover * 150);
            r += ((white.r * 3 / 4 - r) * ice) >> 8; g += ((white.g * 4 / 5 - g) * ice) >> 8; b += ((white.b * 9 / 10 - b) * ice) >> 8;
            /* glitter under the sun or moon */
            float gd = fabsf(x - ox) / (6 + d * 0.5f);
            if (gd < 1 && sinf(x * 0.7f + y * 2.3f + t_total * 3) > 0.55f) {
                int ga = (int)((1 - gd) * a * (1 - cover) * 0.8f);
                r += ((body.r - r) * ga) >> 8; g += ((body.g - g) * ga) >> 8; b += ((body.b - b) * ga) >> 8;
            }
            F[y * W + x] = pack(r, g, b);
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
            for (y = 0; y < len; y++) gput((int)(fx - y * 0.22f), (int)fy + y, rgb(200, 216, 240), 30 + y * 90 / len);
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
                float fx = gl + fmodf(hashf(i, 60 + l) * ww + sinf(t_total * 0.7f + i) * (5 + l * 4) + t_total * (3 + l * 3) + ww * 4, ww);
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
            for (y = 0; y < hs; y++) gput(x, gb - y, mix(w, dim, (hs - y > 3) ? 0.18f : 0), 250);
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
    float sw = sinf(t_total * 0.6f) * 1.6f;
    blob(548, 352, 40, 8, tint(30, 22, 18), no, 140);
    for (i = 0; i < 17; i++) {
        float a = i * 2.39996f, rr = 14 + hashf(i, 70) * 24;
        float lx = 546 + cosf(a) * rr + sw * (1 - (i % 3) * 0.3f), ly = 270 + sinf(a) * rr * 1.25f;
        int k;
        for (k = 1; k < 5; k++)
            blob(546 + (lx - 546) * k / 5.0f, 312 + (ly - 312) * k / 5.0f, 1.6f, 1.6f, tint(70, 100, 56), no, 256);
        leaf(lx, ly, 9 + hashf(i, 71) * 7, 14 - hashf(i, 72) * 5, (i % 4) * 9, rim);
    }
    for (i = 0; i < 38; i++) rect(526 + i * 0.25f, 312 + i, 567 - i * 0.25f, 313 + i, tint(188 - i, 110 - i, 76 - i / 2), 256);
    blob(546.5f, 312, 25, 5, tint(206, 128, 90), rim, 256);

    /* hanging plant */
    rect(175, 0, 176, 44, tint(90, 74, 58), 256);
    for (i = 0; i < 16; i++) rect(166 + i / 3, 44 + i, 186 - i / 3, 45 + i, tint(196, 120, 82), 256);
    for (i = 0; i < 34; i++) {
        int strand = i % 4, k = i / 4;
        float hx = 162 + strand * 9 + sinf(t_total * 0.8f + k * 0.6f + strand) * k * 0.3f + (hashf(i, 80) - 0.5f) * 6;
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
        blob(326 + sinf(k * 7 + t_total + i % 2 * 3) * 7 * k, 380 - k * 54, 2 + k * 5, 2 + k * 5,
             rgb(240, 240, 236), no, (int)(30 * (1 - k)));
    }

    /* sleeping cat */
    float br = sinf(t_total * 1.6f) * 1.3f;
    C fur = tint(232, 158, 82), dk = tint(176, 102, 50), cream = tint(246, 228, 200);
    blob(428, 394, 48, 10, tint(30, 20, 18), no, 130);
    blob(432, 378 - br, 40, 23 + br, fur, rim, 256);
    for (i = -1; i <= 2; i++) blob(434 + i * 12, 361 - br * 2 + i * i, 3, 9, dk, no, 210);
    blob(399, 381, 19, 16, fur, rim, 256);
    for (i = 0; i < 12; i++) {
        rect(385 + i * 0.5f, 360 + i, 386 + i * 1.3f, 361 + i, i < 4 ? dk : fur, 256);
        rect(413 - i * 1.3f, 360 + i, 414 - i * 0.5f, 361 + i, i < 4 ? dk : fur, 256);
    }
    blob(398, 389, 9, 6, cream, no, 256);
    for (i = -5; i <= 5; i++) { /* closed eyes */
        put(390 + i, 380 - i * i / 12 + 2, tint(70, 36, 26), 256);
        put(408 + i, 380 - i * i / 12 + 2, tint(70, 36, 26), 256);
    }
    blob(398, 386, 2.4f, 1.8f, tint(190, 90, 90), no, 256);
    for (i = 0; i < 46; i++) {
        float k = i / 45.0f;
        blob(470 - k * 54, 388 + sinf(k * PI) * 9 + (k > 0.8f ? sinf(t_total * 0.9f) * (k - 0.8f) * 14 : 0), 6 - k, 5.5f - k,
             k > 0.85f ? cream : (i / 6) % 2 ? dk : fur, no, 256);
    }
    blob(412, 397, 9, 5, cream, no, 256);

    /* string lights along the curtain rod */
    for (i = 0; i < 22; i++) {
        float x = 162 + i * 15.1f;
        float y = 66 + fabsf(sinf(i * PI / 4.2f)) * 12;
        float tw = 0.8f + 0.2f * sinf(t_total * 1.1f + i * 1.7f);
        rect(x, y - 3, x + 2, y, tint(70, 56, 44), 256);
        blob(x + 1, y + 2, 2.6f, 3.2f, mix(tint(210, 190, 150), rgb(255, 224, 150), (0.25f + 0.75f * E.lamp) * tw), no, 256);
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
    if (E.day > 0.1f) halo(W / 2, (GT + GB) / 2, 200, 150, scale(E.low, 0.07f * E.day), 16);
    halo(78, 172, 74, 60, scale(rgb(255, 176, 90), 0.34f * E.lamp), 14);
    for (i = 0; i < 22; i++) {
        float tw = 0.8f + 0.2f * sinf(t_total * 1.1f + i * 1.7f);
        halo(163 + i * 15.1f, 68 + fabsf(sinf(i * PI / 4.2f)) * 12, 10, 10, scale(rgb(255, 190, 100), 0.4f * E.lamp * tw), 6);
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

void scene_update(float dt) {
    t_total += dt;
    hour = fmodf(hour + dt * speeds[speed], 24);
    float k = clampf(dt * 0.22f, 0, 1);
    cloud += (tg_cloud[weather] - cloud) * k;
    rain += (tg_rain[weather] - rain) * k;
    mist += (tg_mist[weather] - mist) * k;
    snow += (tg_snow[weather] - snow) * k;
    /* snow settles over about half a minute and melts more slowly */
    cover = clampf(cover + (weather == SNOW ? dt / 30 : -dt / (rain > 0.3f ? 15 : 60)), 0, 1);
    cloudx += dt * (5 + rain * 14);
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
    hour = h; weather = w; cloud = tg_cloud[w]; rain = tg_rain[w]; mist = tg_mist[w]; snow = tg_snow[w];
    cover = w == SNOW ? 1 : 0;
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
        float white = frnd() * 2 - 1;
        lp += (white - lp) * 0.28f;
        lp2 += (white - lp2) * 0.02f;
        brown = brown * 0.995f + white * 0.04f;
        static float wind = 0;
        wind += (white * (0.5f + 0.5f * sinf(2 * PI * (clk % (RATE * 7)) / (RATE * 7))) - wind) * 0.035f;
        float s = wind * snow * 5200 + lp * rain * 2600 + lp2 * 500 + brown * (thunder > 0 ? thunder : 0) * 4200;
        if (rain > 0.1f && (rnd() & 1023) == 0) s += white * 2500 * rain;
        /* slow pad chords, fading in and out every 9 seconds */
        unsigned int len = RATE * 9, pos = clk % len;
        const float *c = chord[(clk / len) & 3];
        float env = sinf(PI * pos / len);
        for (j = 0; j < 3; j++) { ph[j] += c[j] / RATE; if (ph[j] >= 1) ph[j] -= 1; s += sinf(2 * PI * ph[j]) * env * 620; }
        /* birds by day */
        if (bird <= 0 && isday && rain < 0.1f && snow < 0.1f && rnd() % (RATE * 4) == 0) { bird = 3 + rnd() % 4; bt = 0; bfreq = 2300 + frnd() * 1400; }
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
