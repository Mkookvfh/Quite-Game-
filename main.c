#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <libpad.h>
#include <audsrv.h>
#include <timer.h>
#include <malloc.h>
#include <gsKit.h>
#include <dmaKit.h>
#include <gsToolkit.h>
#include <libcdvd.h>
#include "scene.h"

extern unsigned char audsrv_irx[];
extern unsigned int size_audsrv_irx;

static char padbuf[256] __attribute__((aligned(64)));
static short abuf[2048] __attribute__((aligned(64)));

static int refresh_console_date(void) {
    sceCdCLOCK clock;
    int month, day, year;
    if (!sceCdReadClock(&clock) || clock.stat != 0) {
        scene_set_real_date(0, 0, 0);
        return 0;
    }
    month = btoi(clock.month & 0x7f);
    day = btoi(clock.day);
    year = btoi(clock.year);
    if (month < 1 || month > 12 || day < 1 || day > 31 || year > 99) {
        scene_set_real_date(0, 0, 0);
        return 0;
    }
    scene_set_real_date(month, day, 1);
    return 1;
}

static int audio_init(void) {
    struct audsrv_fmt_t fmt;
    int ret;
    sbv_patch_enable_lmb();
    if (SifLoadModule("rom0:LIBSD", 0, NULL) < 0) return 0;
    if (SifExecModuleBuffer(audsrv_irx, size_audsrv_irx, 0, NULL, &ret) < 0) return 0;
    if (audsrv_init() != 0) return 0;
    fmt.freq = RATE; fmt.bits = 16; fmt.channels = 1;
    if (audsrv_set_format(&fmt) != 0) return 0;
    audsrv_set_volume(MAX_VOLUME);
    return 1;
}

static void audio_pump(void) {
    while (audsrv_queued() < 6000 && audsrv_available() >= 2048) {
        scene_audio(abuf, 1024);
        audsrv_play_audio((char *)abuf, 2048);
    }
}

/* light shafts and halos: additive gouraud triangles */
static void draw_glows(GSGLOBAL *gs) {
    const Glow *g;
    int i, n = scene_glows(&g);
    gs->PrimAlphaEnable = GS_SETTING_ON;
    gsKit_set_primalpha(gs, GS_SETREG_ALPHA(0, 2, 0, 1, 0), 0); /* dst + src */
    for (i = 0; i < n; i++, g++)
        gsKit_prim_triangle_gouraud_3d(gs, g->x[0], g->y[0], 1, g->x[1], g->y[1], 1, g->x[2], g->y[2], 1,
                                       GS_SETREG_RGBAQ(g->r[0], g->g[0], g->b[0], 0x80, 0),
                                       GS_SETREG_RGBAQ(g->r[1], g->g[1], g->b[1], 0x80, 0),
                                       GS_SETREG_RGBAQ(g->r[2], g->g[2], g->b[2], 0x80, 0));
    gs->PrimAlphaEnable = GS_SETTING_OFF;
}

int main(void) {
    GSGLOBAL *gs;
    GSTEXTURE tex;
    unsigned int last_buttons = 0;
    int sound, held = 0;
    unsigned int repeat_button = 0;
    float repeat_timer = 0.0f, repeat_delay = 0.35f;
    u64 prev;
    float date_poll = 60.0f;

    SifInitRpc(0);
    sceCdInit(SCECdINIT);
    refresh_console_date();
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);
    padInit(0);
    padPortOpen(0, 0, padbuf);
    sound = audio_init();

    gs = gsKit_init_global();
    if (!gs) return 1;
    gs->Mode = GS_MODE_NTSC;
    gs->Interlace = GS_INTERLACED;
    gs->Field = GS_FIELD;
    gs->Width = 640;
    gs->Height = 448;
    gs->PSM = GS_PSM_CT32;
    gs->DoubleBuffering = GS_SETTING_ON;
    gs->ZBuffering = GS_SETTING_OFF;
    gs->PrimAlphaEnable = GS_SETTING_OFF;
    gs->Dithering = GS_SETTING_OFF;
    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC,
                D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    gsKit_init_screen(gs);
    gsKit_mode_switch(gs, GS_ONESHOT);

    tex.Width = W; tex.Height = H;
    tex.PSM = GS_PSM_CT32;
    tex.Filter = GS_FILTER_NEAREST;
    tex.Clut = NULL; tex.VramClut = 0; tex.Delayed = 0;
    tex.Mem = memalign(128, gsKit_texture_size_ee(W, H, GS_PSM_CT32));
    if (!tex.Mem) return 1;
    gsKit_setup_tbw(&tex);
    tex.Vram = gsKit_vram_alloc(gs, gsKit_texture_size(W, H, GS_PSM_CT32), GSKIT_ALLOC_USERBUFFER);
    if (tex.Vram == GSKIT_ALLOC_ERROR) {
        free(tex.Mem);
        tex.Mem = NULL;
        return 1;
    }

    scene_init();
    prev = GetTimerSystemTime();

    for (;;) {
        struct padButtonStatus st;
        int state = padGetState(0, 0);
        u64 now = GetTimerSystemTime();
        float dt = (float)(u32)(now - prev) / (float)kBUSCLK;
        prev = now;
        if (dt > 0.1f) dt = 0.1f;

        if ((state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) && padRead(0, 0, &st)) {
            unsigned int b = 0xffff ^ st.btns, hit = b & ~last_buttons;
            last_buttons = b;
            if (hit & PAD_CROSS) scene_next_weather();
            if (hit & PAD_CIRCLE) scene_cat_interact();
            if (hit & PAD_UP) scene_speed(1);
            if (hit & PAD_DOWN) scene_speed(-1);
            if (hit & PAD_TRIANGLE) scene_toggle_clock();
            if (hit & PAD_L1) scene_cycle_holiday_mode();
            {
                unsigned int direction = b & (PAD_LEFT | PAD_RIGHT);
                if (direction) {
                    if (!held || direction != repeat_button) {
                        scene_skip((direction & PAD_RIGHT) ? 0.17f : -0.17f);
                        held = 1;
                        repeat_button = direction;
                        repeat_timer = 0.0f;
                        repeat_delay = 0.35f;
                    } else {
                        repeat_timer += dt;
                        if (repeat_timer >= repeat_delay) {
                            scene_skip((direction & PAD_RIGHT) ? 0.17f : -0.17f);
                            repeat_timer -= repeat_delay;
                            repeat_delay = 0.12f;
                        }
                    }
                } else {
                    held = 0;
                    repeat_button = 0;
                    repeat_timer = 0.0f;
                    repeat_delay = 0.35f;
                }
            }
        }

        date_poll += dt;
        if (date_poll >= 60.0f) {
            refresh_console_date();
            date_poll = 0.0f;
        }
        scene_update(dt);
        scene_render((unsigned int *)tex.Mem);
        if (sound) audio_pump();

        SyncDCache(tex.Mem, (u8 *)tex.Mem + gsKit_texture_size_ee(W, H, GS_PSM_CT32));
        gsKit_texture_send_inline(gs, tex.Mem, W, H, tex.Vram, tex.PSM, tex.TBW, GS_CLUT_TEXTURE);
        gsKit_prim_sprite_texture(gs, &tex, 0.0f, 0.0f, 0.0f, 0.0f,
                                  (float)gs->Width, (float)gs->Height, (float)W, (float)H,
                                  1, GS_SETREG_RGBAQ(0x80, 0x80, 0x80, 0x80, 0x00));
        draw_glows(gs);
        gsKit_queue_exec(gs);
        gsKit_finish();
        gsKit_sync_flip(gs);
        if (sound) audio_pump();
    }
    return 0;
}
