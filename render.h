#ifndef RENDER_H
#define RENDER_H
typedef struct { float x, y, dx, dy; int team, keeper, down, dive, kick, off; } RPlayer;
typedef struct {
    RPlayer p[10];
    float bx, by, bz, dust[16][2];
    int dlife[16], cur, next, wide;
} Scene;
void render_init(void);
void render_scene(const Scene *s);
int render_flip(void);
#endif
