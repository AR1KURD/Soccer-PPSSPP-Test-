#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspgum.h>
#include <math.h>
#include <ctype.h>
#include <string.h>
#include "render.h"

typedef struct { float nx, ny, nz, x, y, z; } V;
typedef struct { float x, y, z; } P;
typedef struct { V v[117]; unsigned short i[576], dark[576]; int n, nd; } Mesh;
static unsigned int __attribute__((aligned(16))) list[262144];
static Mesh __attribute__((aligned(16))) sph, cap, low;
static P __attribute__((aligned(16))) flatq[6], wallq[6], net[40];
static int nnet, frame;
typedef struct { float u, v, x, y, z; } T;
static T __attribute__((aligned(16))) tq[6];
static unsigned int __attribute__((aligned(16))) grass[128 * 128], crowd[64 * 128];
static float ex, ey, ez, fx, fy, fz, rx, rz, ux, uy, uz, th;

static int project(float x, float y, float z, int *sx, int *sy) {
    float dx = x - ex, dy = y - ey, dz = z - ez, d = dx * fx + dy * fy + dz * fz;
    if (d < 2) return 0;
    *sx = 240 + (dx * rx + dz * rz) / (d * th * 16 / 9) * 240;
    *sy = 136 - (dx * ux + dy * uy + dz * uz) / (d * th) * 136;
    return (int)d;
}
int render_project(float px, float py, float h, int *sx, int *sy) {
    return project((px - 240) / 10, h, (py - 142) / 10, sx, sy) &&
           *sx > -20 && *sx < 500 && *sy > -20 && *sy < 292;
}

static void textures(void) {
    static const unsigned int shirt[6] = {0xFF2828D0,0xFFD07028,0xFFE8E8E8,0xFF30C8F0,0xFF404040,0xFF40A040};
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++) {
            unsigned int h = (x * 374761393u + y * 668265263u) >> 13;
            int g = (x < 64 ? 148 : 122) + (int)(h % 17) - 8 + ((x * 7 + (y >> 2) * 13) % 11 ? 0 : 18);
            grass[y * 128 + x] = 0xFF000000 | 0x1E0000 | g << 8 | (g / 4);
        }
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 128; x++) {
            unsigned int h = (x / 8 * 73u + y / 16 * 151u) * 2654435761u >> 16;
            int cx = x % 8, cy = 15 - y % 16;
            unsigned int c = 0xFF302820;
            if (cy > 1 && cy < 7 && cx > 1 && cx < 6) c = h & 8 ? 0xFF80B0E0 : 0xFF5078B0;
            else if (cy > 6 && cx > 0 && cx < 7) c = shirt[h % 6];
            crowd[y * 128 + x] = c;
        }
    for (int i = 0; i < 6; i++) {
        static const float c[6][2] = {{0,0},{1,0},{1,1},{0,0},{1,1},{0,1}};
        tq[i] = (T){c[i][0], c[i][1], c[i][0] - .5f, c[i][1], -c[i][1]};
    }
}

/* spin a (height, radius) profile into a smooth indexed mesh */
static void lathe(Mesh *m, const float (*pr)[2], int rings, int seg, int panels) {
    for (int r = 0; r < rings; r++) {
        int a = r ? r - 1 : r, b = r < rings - 1 ? r + 1 : r;
        float ny = -(pr[b][1] - pr[a][1]), nr = pr[b][0] - pr[a][0], l = hypotf(nr, ny);
        for (int s = 0; s <= seg; s++) {
            float t = s * 2 * M_PI / seg, c = cosf(t), k = sinf(t);
            V v = {c * nr / l, ny / l, k * nr / l, c * pr[r][1], pr[r][0], k * pr[r][1]};
            m->v[r * (seg + 1) + s] = v;
        }
    }
    for (int r = 0; r < rings - 1; r++)
        for (int s = 0; s < seg; s++) {
            int a = r * (seg + 1) + s, b = a + seg + 1;
            int q[6] = {a, b, a + 1, a + 1, b, b + 1};
            int d = panels && ((r / 2 + s / 2) & 1) && (r & 2);
            for (int j = 0; j < 6; j++)
                if (d) m->dark[m->nd++] = q[j]; else m->i[m->n++] = q[j];
        }
}

static void build(void) {
    static const float body[8][2] = {{0,0},{.03f,.55f},{.1f,.72f},{.3f,.78f},{.6f,.9f},{.85f,1},{.96f,.8f},{1,0}};
    float s[9][2], w[6][2];
    for (int i = 0; i < 9; i++) { s[i][0] = -cosf(i * M_PI / 8); s[i][1] = sinf(i * M_PI / 8); }
    for (int i = 0; i < 6; i++) { w[i][0] = -cosf(i * M_PI / 5); w[i][1] = sinf(i * M_PI / 5); }
    lathe(&sph, (const float (*)[2])s, 9, 12, 1);
    lathe(&low, (const float (*)[2])w, 6, 6, 0);
    lathe(&cap, body, 8, 10, 0);
    static const float q[6][2] = {{-.5f,-.5f},{.5f,-.5f},{.5f,.5f},{-.5f,-.5f},{.5f,.5f},{-.5f,.5f}};
    for (int i = 0; i < 6; i++) {
        flatq[i] = (P){q[i][0], 0, q[i][1]};
        wallq[i] = (P){q[i][0], q[i][1] + .5f, 0};
    }
    for (int i = 0; i <= 10; i++) {
        net[nnet++] = (P){0, 2.6f, -3 + i * .6f};
        net[nnet++] = (P){1.6f, 0, -3 + i * .6f};
    }
    for (int i = 1; i <= 7; i++) {
        float t = i / 7.0f;
        net[nnet++] = (P){1.6f * t, 2.6f * (1 - t), -3};
        net[nnet++] = (P){1.6f * t, 2.6f * (1 - t), 3};
    }
    textures();
    sceKernelDcacheWritebackAll();
}

static void move(float x, float y, float z) { ScePspFVector3 t = {x, y, z}; sceGumTranslate(&t); }
static void size(float x, float y, float z) { ScePspFVector3 s = {x, y, z}; sceGumScale(&s); }

static void mesh(const Mesh *m, const unsigned short *idx, int n, unsigned int c) {
    sceGuColor(c);
    sceGumDrawArray(GU_TRIANGLES, GU_INDEX_16BIT | GU_NORMAL_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D, n, idx, m->v);
}
static void part(const Mesh *m, float x, float y, float z, float sx, float sy, float sz, unsigned int c) {
    sceGumPushMatrix();
    move(x, y, z); size(sx, sy, sz);
    mesh(m, m->i, m->n, c);
    sceGumPopMatrix();
}
static void plain(int prim, const P *v, int n, unsigned int c) {
    sceGuDisable(GU_LIGHTING);
    sceGuColor(c);
    sceGumDrawArray(prim, GU_VERTEX_32BITF | GU_TRANSFORM_3D, n, 0, v);
    sceGuEnable(GU_LIGHTING);
}
static void flat(float x0, float z0, float x1, float z1, float y, unsigned int c) {
    int nx = (int)((x1 - x0) / 4) + 1, nz = (int)((z1 - z0) / 4) + 1;
    float w = (x1 - x0) / nx, d = (z1 - z0) / nz;
    for (int i = 0; i < nx; i++)
        for (int j = 0; j < nz; j++) {
            sceGumPushMatrix();
            move(x0 + (i + .5f) * w, y, z0 + (j + .5f) * d); size(w, 1, d);
            plain(GU_TRIANGLES, flatq, 6, c);
            sceGumPopMatrix();
        }
}

static void tquad(const unsigned int *tex, int h, float x, float y, float z,
                  float w, float rise, float depth, unsigned int c) {
    sceGuEnable(GU_TEXTURE_2D);
    sceGuDisable(GU_LIGHTING);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexImage(0, 128, h, 128, tex);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGB);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
    sceGuTexScale(1, 1);
    sceGuTexOffset(0, 0);
    sceGuColor(c);
    sceGumPushMatrix(); move(x, y, z); size(w, rise, depth);
    sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 6, 0, tq);
    sceGumPopMatrix();
    sceGuDisable(GU_TEXTURE_2D);
    sceGuEnable(GU_LIGHTING);
}
static void wall(float x, float y, float z, float w, float h, unsigned int c) {
    sceGumPushMatrix(); move(x, y, z); size(w, h, 1);
    plain(GU_TRIANGLES, wallq, 6, c);
    sceGumPopMatrix();
}

static void stand(float turn, float dist, int n, int tiers, int roof) {
    static const unsigned int led[4] = {0xFF2030D0, 0xFF00C0F0, 0xFFC06010, 0xFFE0E0E0};
    sceGumPushMatrix();
    sceGumRotateY(turn);
    for (int i = 0; i < n; i++) {
        float x = (i - n / 2.0f + .5f) * 8;
        unsigned int tint = i % 4 == 0 ? 0xFF7070FF : i % 4 == 2 ? 0xFFFFA070 : 0xFFFFFFFF;
        wall(x, 0, -dist, 7.9f, 1.1f, led[(i + frame / 45) & 3]);
        for (int t = 0; t < tiers; t++) /* crowd with a travelling wave */
            tquad(crowd, 64, x, 1 + t * 2.2f + fmaxf(0, sinf(frame * .08f - i * .8f)) * .25f,
                  -dist - .5f - t * 3, 8, 2.2f, 3, tint);
        float back = -dist - .5f - tiers * 3, top = 1 + tiers * 2.2f;
        if (roof) {
            wall(x, top, back, 8, 1.4f, 0xFF503828);
            wall(x, top + 1.4f, back, 8, .5f, 0xFFE0D0C0);
            flat(x - 4, back, x + 4, back + 5, top + 3, 0xFF403430);
        }
    }
    sceGumPopMatrix();
}

static void stadium(int menu) {
    for (int i = -4; i < 4; i++)
        for (int j = 0; j < 5; j++)
            tquad(grass, 128, i * 8 + 4, 0, 20 - j * 8, 8, 0, 8, 0xFFFFFFFF);
    unsigned int w = 0xFFFFFFFF;
    flat(-23, -12.3f, 23, -12.1f, .05f, w); flat(-23, 12.1f, 23, 12.3f, .05f, w);
    flat(-.1f, -12.2f, .1f, 12.2f, .05f, w);
    for (int i = 0; i < 24; i++) { /* centre circle */
        float a = i * M_PI / 12;
        flat(cosf(a) * 4 - .15f, sinf(a) * 4 - .15f, cosf(a) * 4 + .15f, sinf(a) * 4 + .15f, .05f, w);
    }
    for (int s = -1; s <= 1; s += 2) {
        float x = s * 23;
        flat(x - .1f, -12.2f, x + .1f, 12.2f, .05f, w);
        flat(s * 16 - .1f, -7.2f, s * 16 + .1f, 7.2f, .05f, w);
        flat(s < 0 ? -23 : 16, -7.3f, s < 0 ? -16 : 23, -7.1f, .05f, w);
        flat(s < 0 ? -23 : 16, 7.1f, s < 0 ? -16 : 23, 7.3f, .05f, w);
        part(&cap, x, 0, -3, .18f, 2.7f, .18f, w);
        part(&cap, x, 0, 3, .18f, 2.7f, .18f, w);
        sceGumPushMatrix(); move(x, 2.6f, -3); sceGumRotateX(M_PI / 2);
        part(&cap, 0, 0, 0, .18f, 6, .18f, w);
        sceGumPopMatrix();
        sceGumPushMatrix(); move(x, 0, 0); size(s, 1, 1);
        plain(GU_LINES, net, nnet, 0x80FFFFFF);
        sceGumPopMatrix();
        for (int e = -1; e <= 1; e += 2) {
            part(&cap, x, 0, e * 12.2f, .07f, 1.6f, .07f, w);
            wall(x - s * .4f, 1.1f, e * 12.2f, .7f, .4f, 0xFF00E0FF);
        }
        part(&cap, s * 36, 0, -32, .6f, 22, .6f, 0xFFB0B0B0);
        part(&sph, s * 36, 22, -32, 2.6f, 1.3f, .6f, 0xFFF0FFFF);
    }
    stand(0, 18, 8, 4, 1);
    stand(M_PI / 2, 31, 5, 4, 1);
    stand(-M_PI / 2, 31, 5, 4, 1);
    stand(M_PI, 18, 8, menu ? 4 : 2, menu);
}

static void leg(float x, float swing, float bend, unsigned int sock) {
    sceGumPushMatrix();
    move(x, 1.1f, 0); sceGumRotateX(swing);
    part(&cap, 0, -.6f, 0, .17f, .65f, .17f, 0xFF80B0E0);
    move(0, -.55f, 0); sceGumRotateX(bend);
    part(&cap, 0, -.55f, 0, .14f, .6f, .14f, sock);
    part(&low, 0, -.52f, .1f, .14f, .1f, .26f, 0xFF202020);
    sceGumPopMatrix();
}
static void arm(float x, float swing, unsigned int kit, unsigned int hand) {
    sceGumPushMatrix();
    move(x, 2.0f, 0); sceGumRotateX(swing); sceGumRotateZ(x > 0 ? .15f : -.15f);
    part(&cap, 0, -.45f, 0, .13f, .5f, .13f, kit);
    part(&cap, 0, -.85f, 0, .09f, .45f, .09f, 0xFF80B0E0);
    part(&low, 0, -.9f, 0, .12f, .12f, .12f, hand);
    sceGumPopMatrix();
}

static void player(const RPlayer *p, int i, int far) {
    static float ox[22], oz[22], phase[22];
    float x = (p->x - 240) / 10, z = (p->y - 142) / 10;
    float sp = hypotf(x - ox[i], z - oz[i]);
    ox[i] = x; oz[i] = z;
    if (sp > 1) sp = 0;
    phase[i] += sp * 4;
    float sw = sinf(phase[i]) * fminf(1, sp * 7), bend = fabsf(sw) * .8f;
    unsigned int kit = p->keeper ? (p->team ? 0xFF40C040 : 0xFF00D0F0) : p->team ? 0xFFD06020 : 0xFF2020D0;
    unsigned int hand = p->keeper ? 0xFFFFFFFF : 0xFF80B0E0;

    sceGumPushMatrix();
    move(x, 0, z);
    sceGumRotateY(atan2f(p->dx, p->dy));
    if (p->dive) { move(0, .6f, 0); sceGumRotateZ(1.3f); }
    else if (p->down) { move(0, .4f, 0); sceGumRotateX(-1.35f); }
    leg(-.2f, p->kick ? .5f : sw, bend, kit);
    leg(.2f, p->kick ? -1.3f : -sw, p->kick ? .1f : bend, kit);
    part(&cap, 0, .9f, 0, .4f, .45f, .28f, 0xFFF0F0F0);  /* shorts */
    part(&cap, 0, 1.15f, 0, .46f, 1.0f, .3f, kit);       /* torso */
    if (!far) { arm(-.52f, -sw, kit, hand); arm(.52f, sw, kit, hand); }
    part(&low, 0, 2.38f, 0, .27f, .3f, .27f, 0xFF80B0E0);
    part(&low, 0, 2.52f, -.05f, .29f, .2f, .29f, 0xFF203048);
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
    sceGuEnable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuEnable(GU_LIGHT0);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
}

void render_scene(const Scene *s) {
    static float cx, cz, orbit, roll, lx, lz;
    static const float cam[3][3] = {{27, 31, 42}, {19, 25, 42}, {12, 16, 42}}; /* height, back, fov */
    float x = (s->bx - 240) / 10, z = (s->by - 142) / 10;
    cx += (fminf(11, fmaxf(-11, x)) - cx) * .06f;
    cz += (z * .35f - cz) * .06f;
    const float *k = cam[s->wide];
    ScePspFVector3 eye = {cx, k[0], cz + k[1]}, at = {cx, 0, cz}, up = {0, 1, 0};
    if (s->menu) {
        orbit += .004f;
        eye = (ScePspFVector3){sinf(orbit) * 36, 18, cosf(orbit) * 36};
        at = (ScePspFVector3){0, 0, 0};
    }
    ScePspFVector3 sun = {.4f, 1, .6f};
    frame++;
    ex = eye.x; ey = eye.y; ez = eye.z;
    fx = at.x - ex; fy = at.y - ey; fz = at.z - ez;
    float n = sqrtf(fx * fx + fy * fy + fz * fz);
    fx /= n; fy /= n; fz /= n;
    n = hypotf(fx, fz);
    rx = -fz / n; rz = fx / n;
    ux = -rz * fy; uy = rz * fx - rx * fz; uz = rx * fy;
    th = tanf((s->menu ? 42 : k[2]) * M_PI / 360);

    sceGuStart(GU_DIRECT, list);
    sceGuClearColor(0xFF604030);
    sceGuEnable(GU_FOG);
    sceGuFog(48, 120, 0xFF604030);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuEnable(GU_BLEND);
    sceGuEnable(GU_LIGHTING);
    sceGuLight(0, GU_DIRECTIONAL, GU_DIFFUSE, &sun);
    sceGuLightColor(0, GU_DIFFUSE, 0xFFA0A0A0);
    sceGuAmbient(0xFF808080);
    sceGumMatrixMode(GU_PROJECTION); sceGumLoadIdentity();
    sceGumPerspective(k[2], 16.0f / 9.0f, 2, 150);
    sceGumMatrixMode(GU_VIEW); sceGumLoadIdentity();
    sceGumLookAt(&eye, &at, &up);
    sceGumMatrixMode(GU_MODEL); sceGumLoadIdentity();

    stadium(s->menu);
    for (int i = 0; i < 16; i++)
        if (s->dlife[i])
            part(&low, (s->dust[i][0] - 240) / 10, .2f, (s->dust[i][1] - 142) / 10, .2f, .2f, .2f, 0x9080B0C8);
    for (int i = 0; i < 22; i++) {
        const RPlayer *p = &s->p[i];
        if (p->off) continue;
        float px = (p->x - 240) / 10, pz = (p->y - 142) / 10;
        int sx, sy, depth = project(px, 1.5f, pz, &sx, &sy);
        if (!depth || sx < -50 || sx > 530 || sy < -70 || sy > 340) continue; /* off screen */
        part(&low, px, .08f, pz, .6f, .02f, .6f, 0x70000000);
        if (!s->menu && i == s->cur) part(&low, px, 3.5f, pz, .3f, .45f, .3f, 0xFF00FFFF);
        if (!s->menu && i == s->next) part(&low, px, 3.3f, pz, .2f, .25f, .2f, 0xFFFFFF00);
        player(p, i, depth > 40);
    }
    part(&low, x, .06f, z, .4f, .02f, .4f, 0x90000000);
    float d = hypotf(x - lx, z - lz);
    if (d < 2) roll += d * 2.5f;
    lx = x; lz = z;
    sceGumPushMatrix();
    move(x, .4f + s->bz / 10, z);
    sceGumRotateX(roll); sceGumRotateZ(roll * .6f); size(.4f, .4f, .4f);
    mesh(&sph, sph.i, sph.n, 0xFFFFFFFF);
    mesh(&sph, sph.dark, sph.nd, 0xFF303030);
    sceGumPopMatrix();

    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_FOG);
}

void ui_rect(int x, int y, int w, int h, unsigned int c) {
    short *v = sceGuGetMemory(6 * sizeof(short));
    v[0] = x; v[1] = y; v[2] = 0; v[3] = x + w; v[4] = y + h; v[5] = 0;
    sceGuColor(c);
    sceGuDrawArray(GU_SPRITES, GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, 0, v);
}

/* 3x5 font, one octal digit per row */
void ui_text(int x, int y, int scale, unsigned int c, const char *s) {
    static const char *keys = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-:<>+/";
    static const unsigned short g[] = {
        075557,026227,071747,071717,055711,074717,074757,071111,075757,075717,
        025755,065656,034443,065556,074647,074644,034553,055755,072227,011152,055655,044447,057755,065555,025552,
        065644,025573,065655,034216,072222,055557,055552,055775,055255,055222,071247,
        000700,002020,012421,042124,002720,011244};
    for (; *s; s++, x += 4 * scale) {
        const char *f = strchr(keys, toupper((unsigned char)*s));
        if (!f) continue;
        for (int b = 0; b < 15; b++)
            if (g[f - keys] >> (14 - b) & 1) ui_rect(x + b % 3 * scale, y + b / 3 * scale, scale, scale, c);
    }
}

void render_flip(void) {
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}
