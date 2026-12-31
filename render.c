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
typedef struct { float u, v, x, y, z; } T;
typedef struct { V v[117]; unsigned short i[576], dark[576]; int n, nd; } Mesh;

static unsigned int __attribute__((aligned(16))) list[262144];
static Mesh __attribute__((aligned(16))) sph, cap, low, torso, headm;
static P __attribute__((aligned(16))) flatq[6], wallq[6], net[40];
static T __attribute__((aligned(16))) tq[6];
static unsigned int __attribute__((aligned(16))) grass[128 * 128], crowd[64 * 128];
static int nnet, frame;
static float ex, ey, ez, fx, fy, fz, rx, rz, ux, uy, uz, th;

static int project(float x, float y, float z, int *sx, int *sy) {
    float dx = x - ex, dy = y - ey, dz = z - ez, d = dx * fx + dy * fy + dz * fz;
    if (d < 2) return 0;
    *sx = 240 + (int)((dx * rx + dz * rz) / (d * th * 16.0f / 9.0f) * 240.0f);
    *sy = 136 - (int)((dx * ux + dy * uy + dz * uz) / (d * th) * 136.0f);
    return (int)d;
}

int render_project(float px, float py, float h, int *sx, int *sy) {
    return project((px - 240) / 10, h, (py - 142) / 10, sx, sy) &&
           *sx > -20 && *sx < 500 && *sy > -20 && *sy < 292;
}

static void textures(void) {
    static const unsigned int shirt[8] = {
        0xFF2828D0, 0xFFD06020, 0xFFE8E8E8, 0xFF30B8F0,
        0xFF383842, 0xFF409840, 0xFF282880, 0xFFB0B0B8
    };
    /* Realistic mowed grass stripes with blade noise */
    for (int y = 0; y < 128; y++) {
        for (int x = 0; x < 128; x++) {
            unsigned int h = (x * 374761393u + y * 668265263u) >> 13;
            int stripe = (x < 64) ? 14 : -10;
            int noise = (int)(h % 15) - 7;
            int r = 56 + stripe / 2 + noise / 2;
            int g = 118 + stripe + noise;
            int b = 44 + stripe / 3 + noise / 2;
            grass[y * 128 + x] = 0xFF000000u | ((unsigned int)b << 16) | ((unsigned int)g << 8) | (unsigned int)r;
        }
    }
    /* Dense stadium crowd texture */
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 128; x++) {
            unsigned int h = (x / 8 * 73u + y / 16 * 151u) * 2654435761u >> 16;
            int cx = x % 8, cy = 15 - y % 16;
            unsigned int c = 0xFF282422;
            if (cy > 1 && cy < 7 && cx > 1 && cx < 6)
                c = (h & 8) ? 0xFF88B0D8 : (h & 4) ? 0xFF587498 : 0xFF9AC0E8;
            else if (cy > 6 && cx > 0 && cx < 7)
                c = shirt[h % 8];
            crowd[y * 128 + x] = c;
        }
    }
    for (int i = 0; i < 6; i++) {
        static const float c[6][2] = {{0,0},{1,0},{1,1},{0,0},{1,1},{0,1}};
        tq[i] = (T){c[i][0], c[i][1], c[i][0] - .5f, c[i][1], -c[i][1]};
    }
}

static void lathe(Mesh *m, const float (*pr)[2], int rings, int seg, int panels) {
    m->n = m->nd = 0;
    for (int r = 0; r < rings; r++) {
        int a = r ? r - 1 : r, b = r < rings - 1 ? r + 1 : r;
        float ny = -(pr[b][1] - pr[a][1]), nr = pr[b][0] - pr[a][0];
        float l = hypotf(nr, ny);
        if (l < 0.0001f) l = 1.0f;
        for (int s = 0; s <= seg; s++) {
            float t = s * 2 * M_PI / seg, c = cosf(t), k = sinf(t);
            V v = {c * nr / l, ny / l, k * nr / l, c * pr[r][1], pr[r][0], k * pr[r][1]};
            m->v[r * (seg + 1) + s] = v;
        }
    }
    for (int r = 0; r < rings - 1; r++) {
        for (int s = 0; s < seg; s++) {
            int a = r * (seg + 1) + s, b = a + seg + 1;
            int q[6] = {a, b, a + 1, a + 1, b, b + 1};
            int d = panels && ((r / 2 + s / 2) & 1) && (r & 2);
            for (int j = 0; j < 6; j++)
                if (d) m->dark[m->nd++] = q[j]; else m->i[m->n++] = q[j];
        }
    }
}

static void build(void) {
    static const float limb_p[8][2] = {{0,0},{.04f,.58f},{.14f,.76f},{.38f,.84f},{.65f,.94f},{.86f,1.0f},{.96f,.76f},{1,0}};
    static const float torso_p[8][2] = {{0,0},{.06f,.74f},{.25f,.80f},{.50f,.90f},{.78f,1.05f},{.92f,.92f},{.98f,.58f},{1,0}};
    static const float head_p[8][2]  = {{0,0},{.10f,.55f},{.28f,.86f},{.52f,1.0f},{.72f,.94f},{.88f,.78f},{.96f,.45f},{1,0}};
    float s[9][2], w[6][2];
    for (int i = 0; i < 9; i++) { s[i][0] = -cosf(i * M_PI / 8); s[i][1] = sinf(i * M_PI / 8); }
    for (int i = 0; i < 6; i++) { w[i][0] = -cosf(i * M_PI / 5); w[i][1] = sinf(i * M_PI / 5); }
    lathe(&sph,   (const float (*)[2])s, 9, 12, 1);
    lathe(&low,   (const float (*)[2])w, 6, 6, 0);
    lathe(&cap,   limb_p,  8, 10, 0);
    lathe(&torso, torso_p, 8, 10, 0);
    lathe(&headm, head_p,  8, 10, 0);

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

static void g_move(float x, float y, float z) { ScePspFVector3 t = {x, y, z}; sceGumTranslate(&t); }
static void g_size(float x, float y, float z) { ScePspFVector3 s = {x, y, z}; sceGumScale(&s); }

static void draw_mesh(const Mesh *m, const unsigned short *idx, int n, unsigned int c) {
    sceGuColor(c);
    sceGumDrawArray(GU_TRIANGLES, GU_INDEX_16BIT | GU_NORMAL_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D, n, idx, m->v);
}

static void part(const Mesh *m, float x, float y, float z, float sx, float sy, float sz, unsigned int c) {
    sceGumPushMatrix();
    g_move(x, y, z); g_size(sx, sy, sz);
    draw_mesh(m, m->i, m->n, c);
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
            g_move(x0 + (i + .5f) * w, y, z0 + (j + .5f) * d); g_size(w, 1, d);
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
    sceGumPushMatrix(); g_move(x, y, z); g_size(w, rise, depth);
    sceGumDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 6, 0, tq);
    sceGumPopMatrix();
    sceGuDisable(GU_TEXTURE_2D);
    sceGuEnable(GU_LIGHTING);
}

static void wall(float x, float y, float z, float w, float h, unsigned int c) {
    sceGumPushMatrix(); g_move(x, y, z); g_size(w, h, 1);
    plain(GU_TRIANGLES, wallq, 6, c);
    sceGumPopMatrix();
}

static void stand(float turn, float dist, int n, int tiers, int roof) {
    static const unsigned int led[4] = {0xFFE05020, 0xFFF09010, 0xFF2828D0, 0xFFD0D8E0};
    sceGumPushMatrix();
    sceGumRotateY(turn);
    for (int i = 0; i < n; i++) {
        float x = (i - n / 2.0f + .5f) * 8;
        unsigned int tint = i % 4 == 0 ? 0xFFA0A0FF : i % 4 == 2 ? 0xFFFFC090 : 0xFFE8E8E8;
        wall(x, 0, -dist, 7.9f, 1.15f, led[(i + frame / 45) & 3]);
        for (int t = 0; t < tiers; t++)
            tquad(crowd, 64, x, 1.05f + t * 2.3f + fmaxf(0, sinf(frame * .08f - i * .8f)) * .18f,
                  -dist - .5f - t * 3.1f, 8, 2.3f, 3.1f, tint);
        float back = -dist - .5f - tiers * 3.1f, top = 1.05f + tiers * 2.3f;
        if (roof) {
            wall(x, top, back, 8, 1.6f, 0xFF3A3E44);
            wall(x, top + 1.6f, back, 8, .55f, 0xFFE8EEF2);
            flat(x - 4, back, x + 4, back + 6.5f, top + 3.2f, 0xFF2E3238);
        }
    }
    sceGumPopMatrix();
}

static void stadium(int menu) {
    for (int i = -4; i < 4; i++)
        for (int j = 0; j < 5; j++)
            tquad(grass, 128, i * 8 + 4, 0, 20 - j * 8, 8, 0, 8, 0xFFFFFFFF);
    unsigned int w = 0xF0FFFFFF;
    flat(-23, -12.3f, 23, -12.1f, .05f, w); flat(-23, 12.1f, 23, 12.3f, .05f, w);
    flat(-.1f, -12.2f, .1f, 12.2f, .05f, w);
    for (int i = 0; i < 24; i++) {
        float a = i * M_PI / 12;
        flat(cosf(a) * 4 - .15f, sinf(a) * 4 - .15f, cosf(a) * 4 + .15f, sinf(a) * 4 + .15f, .05f, w);
    }
    for (int s = -1; s <= 1; s += 2) {
        float x = s * 23;
        flat(x - .1f, -12.2f, x + .1f, 12.2f, .05f, w);
        flat(s * 16 - .1f, -7.2f, s * 16 + .1f, 7.2f, .05f, w);
        flat(s < 0 ? -23 : 16, -7.3f, s < 0 ? -16 : 23, -7.1f, .05f, w);
        flat(s < 0 ? -23 : 16, 7.1f, s < 0 ? -16 : 23, 7.3f, .05f, w);
        part(&cap, x, 0, -3, .16f, 2.7f, .16f, w);
        part(&cap, x, 0, 3, .16f, 2.7f, .16f, w);
        sceGumPushMatrix(); g_move(x, 2.6f, -3); sceGumRotateX(M_PI / 2);
        part(&cap, 0, 0, 0, .16f, 6, .16f, w);
        sceGumPopMatrix();
        sceGumPushMatrix(); g_move(x, 0, 0); g_size(s, 1, 1);
        plain(GU_LINES, net, nnet, 0x90FFFFFF);
        sceGumPopMatrix();
        for (int e = -1; e <= 1; e += 2) {
            part(&cap, x, 0, e * 12.2f, .07f, 1.6f, .07f, w);
            wall(x - s * .4f, 1.1f, e * 12.2f, .7f, .4f, 0xFF00E0FF);
        }
        /* Floodlight towers & glowing banks */
        part(&cap, s * 36, 0, -32, .55f, 22, .55f, 0xFF889098);
        part(&sph, s * 36, 22, -32, 3.0f, 1.2f, .6f, 0xFFF4FAFF);
    }
    stand(0, 18, 8, 4, 1);
    stand(M_PI / 2, 31, 5, 4, 1);
    stand(-M_PI / 2, 31, 5, 4, 1);
    stand(M_PI, 18, 8, menu ? 4 : 2, menu);
}

static void leg(float x, float swing, float bend, unsigned int skin, unsigned int sock, unsigned int boot) {
    sceGumPushMatrix();
    g_move(x, 1.12f, 0); sceGumRotateX(swing);
    part(&cap, 0, -.58f, 0, .16f, .62f, .16f, skin);      /* thigh */
    g_move(0, -.54f, 0); sceGumRotateX(bend);
    part(&cap, 0, -.52f, 0, .13f, .56f, .13f, sock);      /* calf/sock */
    part(&low, 0, -.52f, .11f, .13f, .09f, .27f, boot);   /* boot */
    sceGumPopMatrix();
}

static void arm(float x, float swing, unsigned int skin, unsigned int kit, unsigned int hand) {
    sceGumPushMatrix();
    g_move(x, 2.02f, 0); sceGumRotateX(swing); sceGumRotateZ(x > 0 ? .16f : -.16f);
    part(&cap, 0, -.36f, 0, .13f, .40f, .13f, kit);       /* sleeve */
    part(&cap, 0, -.76f, 0, .09f, .42f, .09f, skin);      /* forearm */
    part(&low, 0, -.88f, 0, .11f, .12f, .11f, hand);      /* hand / glove */
    sceGumPopMatrix();
}

static void player(const RPlayer *p, int i, int far) {
    static float ox[22], oz[22], phase[22];
    float x = (p->x - 240) / 10, z = (p->y - 142) / 10;
    float sp = hypotf(x - ox[i], z - oz[i]);
    ox[i] = x; oz[i] = z;
    if (sp > 1) sp = 0;
    phase[i] += sp * 4;
    float sw = sinf(phase[i]) * fminf(1, sp * 7), bend = fabsf(sw) * .82f;

    /* Next-gen realistic kits & skin tone variation */
    static const unsigned int skins[4] = {0xFF8AB0D8, 0xFF7096C0, 0xFF5A78A0, 0xFF9AC2E4};
    static const unsigned int hairs[4] = {0xFF202836, 0xFF3A4452, 0xFF181C24, 0xFF405064};
    unsigned int skin   = skins[i & 3];
    unsigned int hair   = hairs[(i * 3) & 3];
    unsigned int kit    = p->keeper ? (p->team ? 0xFF30C060 : 0xFF20D0F0) : (p->team ? 0xFF704028 : 0xFF2424C8);
    unsigned int shorts = p->keeper ? 0xFF242428 : (p->team ? 0xFF403020 : 0xFFF2F2F2);
    unsigned int sock   = p->keeper ? kit : (p->team ? 0xFF603824 : 0xFFEAEAEA);
    unsigned int boot   = p->team ? 0xFF181818 : 0xFFE0E0E8;
    unsigned int hand   = p->keeper ? 0xFFFFFFFF : skin;

    sceGumPushMatrix();
    g_move(x, 0, z);
    sceGumRotateY(atan2f(p->dx, p->dy));
    if (p->dive) { g_move(0, .6f, 0); sceGumRotateZ(1.3f); }
    else if (p->down) { g_move(0, .38f, 0); sceGumRotateX(-1.35f); }

    leg(-.19f, p->kick ? .52f : sw, bend, skin, sock, boot);
    leg(.19f,  p->kick ? -1.32f : -sw, p->kick ? .1f : bend, skin, sock, boot);

    part(&cap,   0, .92f, 0, .38f, .44f, .27f, shorts);   /* shorts */
    part(&torso, 0, 1.15f, 0, .44f, 1.02f, .29f, kit);    /* athletic tapered torso */
    if (!far) {
        arm(-.51f, -sw, skin, kit, hand);
        arm(.51f,   sw, skin, kit, hand);
    }
    /* Detailed head, neck, hair cap */
    part(&cap,   0, 2.15f, 0, .14f, .22f, .14f, skin);    /* neck */
    part(&headm, 0, 2.28f, 0, .25f, .34f, .26f, skin);    /* sculpted head */
    part(&low,   0, 2.50f, -.04f, .27f, .19f, .27f, hair);/* hair cap */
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
    static const float cam[3][3] = {{26, 30, 42}, {18, 24, 42}, {11, 15, 42}};
    float x = (s->bx - 240) / 10, z = (s->by - 142) / 10;
    cx += (fminf(11, fmaxf(-11, x)) - cx) * .06f;
    cz += (z * .35f - cz) * .06f;
    const float *k = cam[s->wide];
    ScePspFVector3 eye = {cx, k[0], cz + k[1]}, at = {cx, 0, cz}, up = {0, 1, 0};
    if (s->menu) {
        orbit += .004f;
        eye = (ScePspFVector3){sinf(orbit) * 36, 17, cosf(orbit) * 36};
        at = (ScePspFVector3){0, 0, 0};
    }
    /* Atmospheric dusk stadium sky & cool floodlight lighting */
    ScePspFVector3 sun = {.35f, 1.0f, .55f};
    unsigned int sky = 0xFF564B44;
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
    sceGuClearColor(sky);
    sceGuEnable(GU_FOG);
    sceGuFog(44, 118, sky);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuEnable(GU_BLEND);
    sceGuEnable(GU_LIGHTING);
    sceGuLight(0, GU_DIRECTIONAL, GU_DIFFUSE, &sun);
    sceGuLightColor(0, GU_DIFFUSE, 0xFFC0C4CC);
    sceGuAmbient(0xFF70747C);
    sceGumMatrixMode(GU_PROJECTION); sceGumLoadIdentity();
    sceGumPerspective(k[2], 16.0f / 9.0f, 2, 150);
    sceGumMatrixMode(GU_VIEW); sceGumLoadIdentity();
    sceGumLookAt(&eye, &at, &up);
    sceGumMatrixMode(GU_MODEL); sceGumLoadIdentity();

    stadium(s->menu);
    for (int i = 0; i < 16; i++)
        if (s->dlife[i])
            part(&low, (s->dust[i][0] - 240) / 10, .2f, (s->dust[i][1] - 142) / 10, .2f, .2f, .2f, 0x80B0B8C0);
    for (int i = 0; i < 22; i++) {
        const RPlayer *p = &s->p[i];
        if (p->off) continue;
        float px = (p->x - 240) / 10, pz = (p->y - 142) / 10;
        int sx, sy, depth = project(px, 1.5f, pz, &sx, &sy);
        if (!depth || sx < -50 || sx > 530 || sy < -70 || sy > 340) continue;
        part(&low, px, .06f, pz, .62f, .02f, .62f, 0x78000000);
        if (!s->menu && i == s->cur) part(&low, px, 3.45f, pz, .26f, .38f, .26f, 0xFF00FFFF);
        if (!s->menu && i == s->next) part(&low, px, 3.25f, pz, .18f, .22f, .18f, 0xFFFFFF00);
        player(p, i, depth > 42);
    }
    part(&low, x, .05f, z, .4f, .02f, .4f, 0x88000000);
    float d = hypotf(x - lx, z - lz);
    if (d < 2) roll += d * 2.5f;
    lx = x; lz = z;
    sceGumPushMatrix();
    g_move(x, .38f + s->bz / 10, z);
    sceGumRotateX(roll); sceGumRotateZ(roll * .6f); g_size(.38f, .38f, .38f);
    draw_mesh(&sph, sph.i, sph.n, 0xFFFFFFFF);
    draw_mesh(&sph, sph.dark, sph.nd, 0xFF282828);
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
