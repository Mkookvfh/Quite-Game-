#ifndef SCENE_H
#define SCENE_H
#define W 640
#define H 448
#define RATE 22050
enum { CLEAR, CLOUDY, RAIN, STORM, MIST, SNOW, NWEATHER };

/* additive, gouraud-shaded glow triangle: drawn by the GS on PS2 */
typedef struct { float x[3], y[3]; unsigned char r[3], g[3], b[3]; } Glow;
#define MAX_GLOW 256

void scene_init(void);
void scene_update(float dt);
void scene_render(unsigned int *fb);      /* 0x80BBGGRR */
int  scene_glows(const Glow **list);      /* valid after scene_render */
void scene_audio(short *out, int frames); /* mono 16-bit */
void scene_next_weather(void);
void scene_skip(float hours);
void scene_speed(int dir);
void scene_toggle_clock(void);
void scene_cat_interact(void);
void scene_cycle_holiday_mode(void);
void scene_set_real_date(int month, int day, int valid);
void scene_set(float hour, int weather);  /* for previews */
#endif
