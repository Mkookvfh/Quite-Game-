/* renders sample frames on a PC, using the same scene code as the PS2 build */
#include <stdio.h>
#include "scene.h"
static unsigned int fb[W * H];

static void add_glows(void) { /* software stand-in for the GS blend */
    const Glow *g;
    int i, x, y, n = scene_glows(&g);
    for (i = 0; i < n; i++, g++) {
        float d = (g->y[1] - g->y[2]) * (g->x[0] - g->x[2]) + (g->x[2] - g->x[1]) * (g->y[0] - g->y[2]);
        if (d > -0.01f && d < 0.01f) continue;
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++) {
                float a = ((g->y[1] - g->y[2]) * (x + .5f - g->x[2]) + (g->x[2] - g->x[1]) * (y + .5f - g->y[2])) / d;
                float b = ((g->y[2] - g->y[0]) * (x + .5f - g->x[2]) + (g->x[0] - g->x[2]) * (y + .5f - g->y[2])) / d;
                float c = 1 - a - b;
                if (a < 0 || b < 0 || c < 0) continue;
                unsigned int o = fb[y * W + x];
                int r = (o & 255) + (int)(a * g->r[0] + b * g->r[1] + c * g->r[2]);
                int gg = ((o >> 8) & 255) + (int)(a * g->g[0] + b * g->g[1] + c * g->g[2]);
                int bb = ((o >> 16) & 255) + (int)(a * g->b[0] + b * g->b[1] + c * g->b[2]);
                if (r > 255) r = 255;
                if (gg > 255) gg = 255;
                if (bb > 255) bb = 255;
                fb[y * W + x] = 0x80000000u | (bb << 16) | (gg << 8) | r;
            }
    }
}

int main(void) {
    static const float hs[6] = { 9.3f, 17.2f, 10.5f, 22.5f, 14.0f, 6.5f };
    static const int ws[6] = { CLEAR, CLEAR, SNOW, SNOW, RAIN, MIST };
    int i, j;
    scene_init();
    FILE *f = fopen("preview.raw", "wb");
    for (i = 0; i < 6; i++) {
        scene_set(hs[i], ws[i]);
        for (j = 0; j < 90; j++) { scene_update(0.03f * (j < 3)); scene_render(fb); }
        add_glows();
        fwrite(fb, 4, W * H, f);
    }
    fclose(f);
    return 0;
}
