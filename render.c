/* 3D view. Pitch pixels -> world: X = (x-240)/10, Z = (y-142)/10 */
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspgum.h>
#include <math.h>
#include "render.h"

typedef struct { float x, y, z; } V;
static unsigned int __attribute__((aligned(16))) list[65536];
static V __attribute__((aligned(16))) cube[30], ball[24], ring[17], net[40], quad[6];
static int nnet;

static V v(float x, float y, float z) { V r = {x, y, z}; return r; }
static void face(V *o, V a, V b, V c, V d) { o[0]=a; o[1]=b; o[2]=c; o[3]=a; o[4]=c; o[5]=d; }

static void build(void) {
    V a=v(-.5f,0,-.5f), b=v(.5f,0,-.5f), c=v(.5f,0,.5f), d=v(-.5f,0,.5f);
    V e=v(-.5f,1,-.5f), f=v(.5f,1,-.5f), g=v(.5f,1,.5f), h=v(-.5f,1,.5f);
    face(cube, e,f,g,h);      /* top first */
    face(cube+6, d,c,g,h); face(cube+12, a,b,f,e);
    face(cube+18, a,d,h,e); face(cube+24, b,c,g,f);
    face(quad, a,b,c,d);
    int n = 0;
    for (int i = 0; i < 8; i++) { /* octahedron */
        ball[n++] = v(i & 1 ? 1 : -1, 0, 0);
        ball[n++] = v(0, i & 2 ? 1 : -1, 0);
        ball[n++] = v(0, 0, i & 4 ? 1 : -1);
    }
    for (int i = 0; i < 17; i++) ring[i] = v(cosf(i * M_PI / 8), 0, sinf(i * M_PI / 8));
    for (int i = 0; i <= 8; i++) {
        net[nnet++] = v(0, 2.6f, -3 + i * .75f);
        net[nnet++] = v(1.6f, 0, -3 + i * .75f);
    }
    for (int i = 1; i <= 5; i++) {
        float t = i / 5.0f;
        net[nnet++] = v(1.6f * t, 2.6f * (1 - t), -3);
        net[nnet++] = v(1.6f * t, 2.6f * (1 - t), 3);
    }
    sceKernelDcacheWritebackAll();
}

static void draw(int prim, const V *m, int n, unsigned int c) {
    sceGuColor(c);
    sceGumDrawArray(prim, GU_VERTEX_32BITF | GU_TRANSFORM_3D, n, 0, m);
}
static void move(float x, float y, float z) { ScePspFVector3 t = {x, y, z}; sceGumTranslate(&t); }
static void size(float x, float y, float z) { ScePspFVector3 s = {x, y, z}; sceGumScale(&s); }

static void box(float x, float y, float z, float w, float h, float d, unsigned int c) {
    sceGumPushMatrix();
    move(x, y, z); size(w, h, d);
    draw(GU_TRIANGLES, cube, 6, c);
    draw(GU_TRIANGLES, cube + 6, 24, (((c >> 2) & 0x3F3F3F) * 3) | 0xFF000000);
    sceGumPopMatrix();
}

/* flat area cut into small tiles so the PSP does not drop big triangles */
static void flat(float x0, float z0, float x1, float z1, float y, unsigned int c) {
    int nx = (int)((x1 - x0) / 4) + 1, nz = (int)((z1 - z0) / 4) + 1;
    float w = (x1 - x0) / nx, d = (z1 - z0) / nz;
    for (int i = 0; i < nx; i++)
        for (int j = 0; j < nz; j++) {
            sceGumPushMatrix();
            move(x0 + (i + .5f) * w, y, z0 + (j + .5f) * d); size(w, 1, d);
            draw(GU_TRIANGLES, quad, 6, c);
            sceGumPopMatrix();
        }
}

static void stadium(void) {
    for (int i = 0; i < 14; i++)
        flat(-28 + i * 4, -15, -24 + i * 4, 15, 0, i & 1 ? 0xFF2E8B22 : 0xFF279A2C);
    unsigned int w = 0xFFFFFFFF;
    float y = .03f;
    flat(-23, -12.3f, 23, -12.1f, y, w); flat(-23, 12.1f, 23, 12.3f, y, w);
    flat(-23.1f, -12.2f, -22.9f, 12.2f, y, w); flat(22.9f, -12.2f, 23.1f, 12.2f, y, w);
    flat(-.1f, -12.2f, .1f, 12.2f, y, w);
    for (int s = -1; s <= 1; s += 2) { /* penalty boxes and goals */
        float x = s * 16;
        flat(x - .1f, -7.2f, x + .1f, 7.2f, y, w);
        flat(s < 0 ? -23 : 16, -7.3f, s < 0 ? -16 : 23, -7.1f, y, w);
        flat(s < 0 ? -23 : 16, 7.1f, s < 0 ? -16 : 23, 7.3f, y, w);
        box(s * 23, 0, -3, .25f, 2.6f, .25f, w); box(s * 23, 0, 3, .25f, 2.6f, .25f, w);
        box(s * 23, 2.6f, 0, .25f, .25f, 6.25f, w);
        sceGumPushMatrix();
        move(s * 23, 0, 0); size(s, 1, 1);
        draw(GU_LINES, net, nnet, 0xFFD0D0D0);
        sceGumPopMatrix();
    }
    static const unsigned int ad[4] = {0xFF2030D0, 0xFF00C0F0, 0xFFC06010, 0xFFFFFFFF};
    for (int i = 0; i < 14; i++) {
        float x = -26 + i * 4;
        box(x, 0, -14, 3.9f, 1.2f, .3f, ad[i & 3]);
        for (int t = 0; t < 3; t++) { /* stand with crowd blocks */
            box(x, 0, -16 - t * 2.5f, 4, 2 + t * 1.6f, 2.5f, 0xFF707070);
            for (int k = 0; k < 4; k++)
                box(x - 1.5f + k, 2 + t * 1.6f, -16 - t * 2.5f, .5f, .7f, .5f, ad[(i + k + t) & 3]);
        }
    }
}

static void limb(float x, float y, float swing, float len, float wide, unsigned int c, unsigned int end) {
    sceGumPushMatrix();
    move(x, y, 0); sceGumRotateX(swing);
    box(0, -len, 0, wide, len, wide, c);
    box(0, -len - .2f, 0, wide + .06f, .25f, wide + .1f, end);
    sceGumPopMatrix();
}

static void player(const RPlayer *p, int i) {
    static float ox[10], oz[10], phase[10];
    float x = (p->x - 240) / 10, z = (p->y - 142) / 10;
    float sp = hypotf(x - ox[i], z - oz[i]);
    ox[i] = x; oz[i] = z;
    if (sp > 1) sp = 0;
    phase[i] += sp * 4;
    float sw = sinf(phase[i]) * fminf(1.1f, sp * 7); /* faster = longer stride */
    unsigned int kit = p->keeper ? (p->team ? 0xFF40C040 : 0xFF00E0FF) : p->team ? 0xFFE06020 : 0xFF2020E0;
    unsigned int skin = 0xFF80B0E0;

    sceGumPushMatrix();
    move(x, 0, z);
    sceGumRotateY(atan2f(p->dx, p->dy));
    if (p->dive) { move(0, .6f, 0); sceGumRotateZ(1.3f); }
    else if (p->down) { move(0, .4f, 0); sceGumRotateX(-1.35f); }
    limb(-.22f, 1, p->kick ? .6f : sw, .8f, .28f, skin, 0xFF202020);
    limb(.22f, 1, p->kick ? -1.3f : -sw, .8f, .28f, skin, 0xFF202020);
    box(0, .8f, 0, .8f, .35f, .46f, 0xFFF0F0F0);
    box(0, 1.15f, 0, .8f, .9f, .44f, kit);
    limb(-.55f, 1.95f, -sw, .75f, .2f, kit, p->keeper ? 0xFFFFFFFF : skin);
    limb(.55f, 1.95f, sw, .75f, .2f, kit, p->keeper ? 0xFFFFFFFF : skin);
    box(0, 2.1f, 0, .46f, .46f, .46f, skin);
    box(0, 2.56f, -.02f, .5f, .14f, .5f, 0xFF203050);
    sceGumPopMatrix();
}

static void circle(float x, float z, float r, unsigned int c) {
    sceGumPushMatrix();
    move(x, .06f, z); size(r, 1, r);
    draw(GU_LINE_STRIP, ring, 17, c);
    sceGumPopMatrix();
}

void render_init(void) {
    build();
    sceGuInit();
    sceGuStart(GU_DIRECT, list);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, 512);
    sceGuDispBuffer(480, 272, (void *)0x88000, 512);
    sceGuDepthBuffer((void *)0x110000, 512);
    sceGuOffset(2048 - 240, 2048 - 136);
    sceGuViewport(2048, 2048, 480, 272);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
}

void render_scene(const Scene *s) {
    static float cx, cz, roll, lx, lz;
    float x = (s->bx - 240) / 10, z = (s->by - 142) / 10;
    cx += (fminf(15, fmaxf(-15, x)) - cx) * .08f;
    cz += (z * .5f - cz) * .08f;
    ScePspFVector3 eye = {cx, s->wide ? 17 : 10, cz + (s->wide ? 21 : 13)};
    ScePspFVector3 at = {cx, .5f, cz - 1}, up = {0, 1, 0};

    sceGuStart(GU_DIRECT, list);
    sceGuClearColor(0xFFE8B878);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    sceGumMatrixMode(GU_PROJECTION); sceGumLoadIdentity();
    sceGumPerspective(s->wide ? 45 : 42, 16.0f / 9.0f, 2, 150);
    sceGumMatrixMode(GU_VIEW); sceGumLoadIdentity();
    sceGumLookAt(&eye, &at, &up);
    sceGumMatrixMode(GU_MODEL); sceGumLoadIdentity();

    stadium();
    for (int i = 0; i < 16; i++)
        if (s->dlife[i])
            box((s->dust[i][0] - 240) / 10, .1f, (s->dust[i][1] - 142) / 10, .3f, .3f, .3f, 0xFF80B0C8);
    for (int i = 0; i < 10; i++) {
        const RPlayer *p = &s->p[i];
        if (p->off) continue;
        float px = (p->x - 240) / 10, pz = (p->y - 142) / 10;
        if (i == s->cur) circle(px, pz, 1, 0xFF00FFFF);
        if (i == s->next) circle(px, pz, .75f, 0xFFFFFF00);
        player(p, i);
    }
    flat(x - .3f, z - .3f, x + .3f, z + .3f, .05f, 0xFF104010); /* ball shadow */
    float d = hypotf(x - lx, z - lz);
    if (d < 2) roll += d * 2.5f;
    lx = x; lz = z;
    sceGumPushMatrix();
    move(x, .4f + s->bz / 10, z);
    sceGumRotateX(roll); sceGumRotateZ(roll * .6f);
    size(.4f, .4f, .4f);
    draw(GU_TRIANGLES, ball, 12, 0xFFFFFFFF);
    draw(GU_TRIANGLES, ball + 12, 12, 0xFF404040);
    sceGumPopMatrix();
    sceGuFinish();
    sceGuSync(0, 0);
}

int render_flip(void) { return (int)sceGuSwapBuffers(); }
