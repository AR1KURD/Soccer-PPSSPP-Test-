#ifndef RENDER_H
#define RENDER_H

typedef struct {
    float x, y, dx, dy;
    int team, keeper, down, dive, kick, off;
} RPlayer;

typedef struct {
    RPlayer p[22];
    float bx, by, bz, dust[16][2];
    int dlife[16], cur, next, wide, menu;
} Scene;

void render_init(void);
void render_scene(const Scene *s);   /* 3D pass, then ready for 2D */
void ui_rect(int x, int y, int w, int h, unsigned int c);
void ui_text(int x, int y, int scale, unsigned int c, const char *s);
int render_project(float px, float py, float h, int *sx, int *sy);
void render_flip(void);

#endif
