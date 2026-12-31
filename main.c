#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspaudio.h>
#include <math.h>
#include <stdlib.h>

PSP_MODULE_INFO("AriSoccer", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER);

#define WHITE 0xFFFFFFFF
#define GRASS 0xFF2E8B22
#define DARK  0xFF202020
#define RED   0xFF2020E0
#define BLUE  0xFFE06020
#define YELLOW 0xFF00FFFF
#define HALF (90 * 60)

typedef struct { float x, y, dx, dy; int wait, stun; } Player;
static Player p[10];
static float bx, by, bvx, bvy;
static int owner, cur, score[2], clock_, half, level = 1, hold;
static int air, slide, slider, tap, chase;
static int xheld, slideCool, rush, rushCool, legend;
static int card[10], dead, taker, deadT, last, pw, airT, bounces, runT, stam, msgT;
static unsigned int chg;
static float spin;
static const char *msg = "";
#define OFF(i) (card[i] > 1)
static int en[10], stop, goalT, dul[16], dn;
static float dux[16], duy[16], camx = 240, camy = 145, zoom = 1;
static volatile int snd, crowd; /* snd: 1 whistle, 2 thud, 3 clang */
static unsigned int *vram;
static int off;
static const float homeX[5] = {25, 110, 110, 190, 225};
static const float homeY[5] = {142, 80, 204, 110, 175};

static int exit_cb(int a, int b, void *c) { sceKernelExitGame(); return 0; }
static int cb_thread(SceSize args, void *argp) {
    sceKernelRegisterExitCallback(sceKernelCreateCallback("exit", exit_cb, NULL));
    sceKernelSleepThreadCB();
    return 0;
}

static void rect(int x, int y, int w, int h, unsigned int c) {
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > 480) x1 = 480;
    if (y1 > 272) y1 = 272;
    for (int j = y; j < y1; j++) {
        unsigned int *q = vram + j * 512 + x;
        for (int i = x; i < x1; i++) *q++ = c;
    }
}

/* draw in pitch coordinates, through the camera */
static void wr(float x, float y, float w, float h, unsigned int c) {
    int x0 = (x - camx) * zoom + 240, y0 = (y - camy) * zoom + 145;
    int x1 = (x + w - camx) * zoom + 240, y1 = (y + h - camy) * zoom + 145;
    if (y0 < 18) y0 = 18;
    if (x1 > x0 && y1 > y0) rect(x0, y0, x1 - x0, y1 - y0, c);
}

static int audio_thread(SceSize args, void *argp) {
    static short buf[2][2048];
    int ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, 1024, PSP_AUDIO_FORMAT_STEREO);
    int t = 0, total = 0, type = 0, f = 0, low = 0, vol = 0;
    unsigned int seed = 1;
    if (ch < 0) return 0;
    while (1) {
        if (snd) { type = snd; snd = 0; t = 0; total = type == 1 ? 20000 : type == 2 ? 3000 : 18000; }
        vol += (crowd - vol) / 8;
        for (int i = 0; i < 1024; i++) {
            seed = seed * 1103515245u + 12345;
            low += ((int)(seed >> 18) - 8192 - low) / 8;
            int v = low * vol / 100;
            if (t < total) {
                int env = 256 * (total - t) / total;
                if (type == 1) v += (t / 8) & 1 ? 2500 : -2500;
                else if (type == 2) v += ((t / 200) & 1 ? 5000 : -5000) * env / 256;
                else v += (((t / 18) & 1 ? 2500 : -2500) + ((t / 13) & 1 ? 2500 : -2500)) * env / 256;
                t++;
            }
            buf[f][2 * i] = buf[f][2 * i + 1] = v;
        }
        sceAudioOutputBlocking(ch, PSP_AUDIO_VOLUME_MAX, buf[f]);
        f ^= 1;
    }
    return 0;
}

static void kickoff(void) {
    for (int i = 0; i < 10; i++) {
        int k = i % 5;
        p[i].x = i < 5 ? homeX[k] : 480 - homeX[k];
        p[i].y = homeY[k];
        p[i].dx = i < 5 ? 1 : -1;
        p[i].dy = 0;
        p[i].wait = p[i].stun = 0;
    }
    bx = 240; by = 142; bvx = bvy = 0; owner = -1; cur = 4; hold = 0;
    air = slide = tap = chase = 0;
    xheld = slideCool = rush = rushCool = 0;
    dead = chg = bounces = runT = msgT = 0; spin = 0; stop = goalT = 0; snd = 1;
    for (int i = 0; i < 10; i++) en[i] = 180;
}

static float dist(float x, float y, float a, float b) { return hypotf(a - x, b - y); }

static void move(int i, float tx, float ty, float speed) {
    float d = dist(p[i].x, p[i].y, tx, ty);
    if (d < 2 || p[i].stun || (dead && i == owner)) return;
    p[i].dx = (tx - p[i].x) / d;
    p[i].dy = (ty - p[i].y) / d;
    p[i].x += p[i].dx * speed;
    p[i].y += p[i].dy * speed;
}

static void kick(float tx, float ty, float power) {
    float d = dist(bx, by, tx, ty) + 0.01f;
    bvx = (tx - bx) / d * power;
    bvy = (ty - by) / d * power;
    p[owner].wait = 20;
    air = bounces = 0; spin = 0; snd = 2;
    owner = -1;
}

static int nearest(int team, int skip) {
    int best = -1;
    for (int i = team * 5 + 1; i < team * 5 + 5; i++)
        if (i != skip && !OFF(i) && (best < 0 || dist(p[i].x, p[i].y, bx, by) < dist(p[best].x, p[best].y, bx, by))) best = i;
    return best;
}

static int mate(int from) {
    int team = from / 5, best = -1;
    float bestScore = -10000;
    for (int i = team * 5 + 1; i < team * 5 + 5; i++) {
        if (i == from || OFF(i)) continue;
        float ux = p[i].x - p[from].x, uy = p[i].y - p[from].y;
        float d = hypotf(ux, uy) + 0.01f;
        float s = (ux * p[from].dx + uy * p[from].dy) / d * 200 - d;
        if (s > bestScore) { bestScore = s; best = i; }
    }
    return best;
}

static void restart(int team, float x, float y, int gk, const char *text) {
    bx = x; by = y;
    int t = gk ? team * 5 : nearest(team, -1);
    owner = taker = t; last = team; dead = 1; msg = text; msgT = 120;
    deadT = hold = air = bounces = slide = chase = chg = 0; spin = bvx = bvy = 0;
    p[t].x = x; p[t].y = y; p[t].stun = p[t].wait = 0;
    p[t].dy = y < 40 ? 1 : y > 240 ? -1 : 0;
    p[t].dx = p[t].dy ? 0 : x < 240 ? 1 : -1;
    if (!team && !gk) cur = t;
}

static void foul(int who, int victim, int booked) {
    int team = victim / 5, reds = 0;
    float x = p[victim].x, y = p[victim].y;
    int pen = (team ? x < 80 : x > 400) && y > 70 && y < 214;
    for (int i = who / 5 * 5; i < who / 5 * 5 + 5; i++) reds += OFF(i);
    snd = 1;
    if (booked && who % 5 && reds < 2) card[who]++;
    if (pen) { x = team ? 60 : 420; y = 142; }
    restart(team, x, y, 0, OFF(who) ? "RED CARD!" : pen ? "PENALTY!" : booked ? "FOUL - YELLOW" : "FREE KICK");
    if (pen)
        for (int i = 0; i < 10; i++)
            if (i != taker && i % 5) p[i].x = team ? 110 : 370;
}

static int nextPlayer(void) {
    int n = nearest(0, -1);
    return n == cur ? nearest(0, cur) : n;
}

static void update(SceCtrlData *pad, unsigned int pressed) {
    if (stop) { stop--; return; }
    if (goalT) { if (!--goalT) kickoff(); return; }
    float ai = 1.0f + level * 0.25f;
    if (OFF(cur)) cur = nearest(0, -1);
    /* radial deadzone on the nub, normalised 8-way D-pad */
    float ix = (pad->Lx - 128) / 127.0f, iy = (pad->Ly - 128) / 127.0f;
    float m0 = hypotf(ix, iy), mag = 0;
    if (m0 > 0.3f) {
        mag = (m0 - 0.3f) / 0.6f;
        if (mag > 1) mag = 1;
        ix /= m0; iy /= m0;
    } else ix = iy = 0;
    int dpx = !!(pad->Buttons & PSP_CTRL_RIGHT) - !!(pad->Buttons & PSP_CTRL_LEFT);
    int dpy = !!(pad->Buttons & PSP_CTRL_DOWN) - !!(pad->Buttons & PSP_CTRL_UP);
    if (dpx || dpy) {
        float d = hypotf(dpx, dpy);
        ix = dpx / d; iy = dpy / d; mag = 1;
    }

    if (owner > 0 && owner < 5) cur = owner;
    else if (owner != 0 && (pressed & PSP_CTRL_LTRIGGER)) {
        cur = nextPlayer();
    }

    float sp = 1.6f;
    if ((pad->Buttons & PSP_CTRL_RTRIGGER) && en[cur] > 0 && (mag > 0 || (pad->Buttons & PSP_CTRL_CROSS))) {
        sp = 2.1f; en[cur]--;
    }
    if (owner >= 0) chase = 0;
    /* X: a press only counts if it began while defending */
    if (!(pad->Buttons & PSP_CTRL_CROSS)) xheld = 0;
    else if ((pressed & PSP_CTRL_CROSS) && owner != cur) xheld = 1;
    else if (xheld) xheld++;

    if (xheld > 9 && owner != cur) move(cur, bx, by, sp);
    else if (mag > 0) move(cur, p[cur].x + ix * 10, p[cur].y + iy * 10, sp * (0.4f + 0.6f * mag));
    else if (chase && owner < 0) move(cur, bx, by, sp);

    if (slideCool) slideCool--;
    if (owner >= 5 && (pad->Buttons & PSP_CTRL_TRIANGLE) && !rushCool) {
        if (++rush > 90) { rush = 0; rushCool = 120; }
    } else if (rush) { rush = 0; rushCool = 120; }
    else if (rushCool) rushCool--;

    if (dead && owner == cur && mag > 0) { p[cur].dx = ix; p[cur].dy = iy; }
    if (owner != cur) chg = 0;
    if (owner == cur) {
        int m = mate(cur);
        if (!chg) {
            chg = pressed & (PSP_CTRL_SQUARE | PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE);
            pw = 0;
            if (!chg && (pressed & PSP_CTRL_CROSS)) { kick(p[m].x, p[m].y, 5); cur = m; chase = 1; }
        } else if (pad->Buttons & chg) {
            if (pw < 45) pw++;
        } else {
            float f = pw / 45.0f, tx = p[m].x, ty = p[m].y;
            if (pw < 7) { /* feint: wrong-foot close defenders */
                for (int i = 6; i < 10; i++)
                    if (dist(p[i].x, p[i].y, bx, by) < 24) p[i].stun = 18;
            } else if (chg & PSP_CTRL_SQUARE) {
                kick(475, 142 + iy * 45 + rand() % 11 - 5, 4 + 4 * f);
                spin = -iy * 0.07f;
            } else if (chg & PSP_CTRL_CIRCLE) {
                tx += (f - 0.5f) * 90;
                kick(tx, ty, 5);
                air = airT = 30 + (int)(20 * f); bounces = 2;
                bvx = (tx - bx) / airT; bvy = (ty - by) / airT;
                cur = m; chase = 1;
            } else {
                tx += 20 + 80 * f;
                kick(tx > 460 ? 460 : tx, ty, 4 + 3 * f);
                cur = m; chase = 1; runT = 90;
            }
            chg = 0;
        }
    } else {
        if (pressed & PSP_CTRL_CROSS) {
            /* double tap: push / shirt pull */
            if (!dead && tap && owner >= 5 && owner % 5 && dist(p[cur].x, p[cur].y, p[owner].x, p[owner].y) < 18) {
                p[owner].stun = 20;
                if (rand() % 3 == 0) foul(cur, owner, rand() % 3 == 0);
                else if (rand() % 3) {
                    p[owner].wait = 35;
                    bvx = p[cur].dx * 1.5f; bvy = p[cur].dy * 1.5f;
                    owner = -1;
                }
            }
            tap = 14; /* about 230 ms */
        }
        if ((pressed & PSP_CTRL_CIRCLE) && !slide && !slideCool && !p[cur].stun && !dead) { slider = cur; slide = 18; }
    }
    if (tap) tap--;
    if (runT) runT--;
    if (dead && owner != taker) dead = 0;
    if (dead && owner >= 5 && owner % 5 && ++deadT > 60) {
        if (bx < 80 && by > 70 && by < 214) kick(5, 118 + rand() % 48, 7);
        else { int m = mate(owner); kick(p[m].x, p[m].y, 5); }
    }
    for (int i = 0; i < 10; i++) if (en[i] < 180 && (clock_ & 1)) en[i]++;
    for (int i = 0; i < 16; i++) if (dul[i]) dul[i]--;
    crowd = bx < 120 || bx > 360 ? 70 : 15;

    if (slide) {
        Player *s = &p[slider];
        s->x += s->dx * 3; s->y += s->dy * 3;
        if (slide % 3 == 0) { dux[dn] = s->x - s->dx * 6; duy[dn] = s->y + 3; dul[dn] = 20; dn = (dn + 1) % 16; }
        if (owner >= 5 && owner % 5 && dist(s->x, s->y, p[owner].x, p[owner].y) < 11 &&
            dist(s->x, s->y, bx, by) >= 9) { foul(slider, owner, 1); return; }
        if (!air && (owner < 0 || (owner >= 5 && owner % 5)) && dist(s->x, s->y, bx, by) < 11) {
            if (owner >= 0) { p[owner].stun = 30; p[owner].wait = 40; }
            owner = -1;
            bvx = s->dx * 3.5f; bvy = s->dy * 3.5f;
        }
        if (--slide == 0) { s->stun = 30; slideCool = 60; }
    }

    for (int i = 0; i < 10; i++) {
        int team = i / 5, k = i % 5;
        if (OFF(i)) { p[i].x = -50; continue; }
        if (p[i].wait) p[i].wait--;
        if (p[i].stun) p[i].stun--;
        if (k == 0) {
            float ty = by < 115 ? 115 : by > 169 ? 169 : by;
            if (!team && rush) move(i, bx, by, 2.0f);
            else move(i, team ? 455 : 25, ty, team ? ai : 1.4f);
        } else if (i != cur) {
            float s = team ? ai : 1.25f;
            if (team && i == owner && !dead) {
                move(i, 10, 142, s);
                if (p[i].x < 140 && rand() % 20 == 0) kick(5, 120 + rand() % 45, 6);
                else if (dist(p[i].x, p[i].y, p[cur].x, p[cur].y) < 22 && rand() % 30 == 0) {
                    int m = mate(i);
                    kick(p[m].x, p[m].y, 5);
                }
            } else if (i == nearest(team, -1) && (owner < 0 || (team && owner < 5))) {
                move(i, bx, by, s);
            } else if (!team && owner >= 5 && (pad->Buttons & PSP_CTRL_SQUARE) && i == nearest(0, cur) && en[i]) {
                en[i]--;
                if (dist(p[i].x, p[i].y, bx, by) > 35) /* cut the angle to goal */
                    move(i, bx - (bx - 10) * 0.15f, by + (142 - by) * 0.15f, 1.9f);
                else move(i, bx, by, 1.8f);
            } else if (!team && runT) {
                move(i, k > 2 ? p[i].x + 80 : bx + 40, p[i].y, 1.7f);
            } else {
                float hx = team ? 480 - homeX[k] : homeX[k];
                move(i, hx + (bx - 240) * 0.5f, homeY[k] + (by - 142) * 0.25f, s);
            }
        }
        if (dead && k && team != owner / 5 && dist(p[i].x, p[i].y, bx, by) < 35)
            p[i].x = bx < 240 ? bx + 40 : bx - 40;
        if (p[i].x < 14) p[i].x = 14;
        if (p[i].x > 466) p[i].x = 466;
        if (p[i].y < 24) p[i].y = 24;
        if (p[i].y > 261) p[i].y = 261;
    }

    for (int i = 0; i < 10; i++) {
        if (dead || OFF(i) || i == owner || p[i].wait || p[i].stun || air > 6 || (slide && i == slider) || dist(p[i].x, p[i].y, bx, by) > (i % 5 ? 8 : 11)) continue;
        if (owner >= 0 && (owner / 5 == i / 5 || owner % 5 == 0 || rand() % 15)) continue;
        if (owner >= 0 && owner < 5 && i >= 5 && rand() % 12 == 0) { foul(i, owner, rand() % 3 == 0); return; }
        if (owner < 0 && i == cur && sp > 2 && hypotf(bvx, bvy) > 2) { /* heavy first touch */
            bvx = p[i].dx * 3.2f; bvy = p[i].dy * 3.2f; p[i].wait = 12; continue;
        }
        if (owner >= 0) p[owner].wait = 30;
        owner = i; hold = 0;
    }

    if (owner >= 0) {
        bx = p[owner].x + p[owner].dx * 7;
        by = p[owner].y + p[owner].dy * 7;
        bvx = bvy = 0;
        if (owner % 5 == 0 && ++hold > 45) {
            int m = mate(owner);
            kick(p[m].x, p[m].y, 6);
        }
    } else {
        bx += bvx; by += bvy;
        bvy += spin; spin *= 0.97f;
        if (air) {
            if (!--air && bounces) { bounces--; air = airT = bounces ? 16 : 10; bvx *= 0.7f; bvy *= 0.7f; }
        }
        else { bvx *= 0.98f; bvy *= 0.98f; }
    }

    if (msgT) msgT--;
    if (dead) return;
    if (owner >= 0) last = owner / 5;
    /* posts, and the bar for high balls */
    if (owner < 0 && (bx + bvx < 11 || bx + bvx > 469) &&
        (fabsf(by - 112) < 4 || fabsf(by - 172) < 4 || (air > 8 && by > 112 && by < 172))) {
        bvx = -bvx * 0.7f; air = bounces = 0; stop = 6; snd = 3; crowd = 100;
        return;
    }
    if (by < 22 || by > 263)
        restart(!last, bx < 14 ? 14 : bx > 466 ? 466 : bx, by < 22 ? 24 : 261, 0, "THROW IN");
    else if (bx < 10 || bx > 470) {
        int def = bx > 470;
        if (by > 112 && by < 172) { score[bx < 10]++; goalT = 60; stop = 8; snd = 1; crowd = 100; msg = "GOAL!"; msgT = 60; }
        else if (last == def) restart(!def, def ? 466 : 14, by < 142 ? 24 : 261, 0, "CORNER");
        else restart(def, def ? 455 : 25, 142, 1, "GOAL KICK");
    }
}

static void draw(int state) {
    vram = (unsigned int *)(0x44000000 + off);
    pspDebugScreenSetOffset(off);
    rect(0, 0, 480, 272, state ? GRASS : DARK);
    if (state) {
        /* frame the ball, the current player and the two closest opponents */
        float x0 = bx, x1 = bx, y0 = by, y1 = by;
        int a = nearest(1, -1), list[3] = {cur, a, nearest(1, a)};
        for (int i = 0; i < 3; i++) {
            Player *q = &p[list[i]];
            if (dist(q->x, q->y, bx, by) > 170) continue;
            x0 = fminf(x0, q->x); x1 = fmaxf(x1, q->x);
            y0 = fminf(y0, q->y); y1 = fmaxf(y1, q->y);
        }
        float z = fminf(300 / (x1 - x0 + 1), 160 / (y1 - y0 + 1));
        zoom += (fminf(1.5f, fmaxf(1, z)) - zoom) * 0.04f;
        camx += ((x0 + x1) / 2 - camx) * 0.08f;
        camy += ((y0 + y1) / 2 - camy) * 0.08f;
        camx = fminf(480 - 240 / zoom, fmaxf(240 / zoom, camx));
        camy = fminf(272 - 127 / zoom, fmaxf(18 + 127 / zoom, camy));

        wr(10, 20, 460, 2, WHITE); wr(10, 263, 460, 2, WHITE);
        wr(10, 20, 2, 245, WHITE); wr(468, 20, 2, 245, WHITE);
        wr(239, 20, 2, 245, WHITE);
        wr(0, 112, 10, 60, WHITE); wr(470, 112, 10, 60, WHITE);
        for (int i = 0; i < 16; i++)
            if (dul[i]) wr(dux[i], duy[i], 3, 3, 0xFF80B0C8);
        if (owner < 0 || owner >= 5) {
            int n = nextPlayer();
            wr(p[n].x - 5, p[n].y - 11, 11, 2, 0xFFFFFF00);
        }
        for (int i = 0; i < 10; i++) {
            if (OFF(i)) continue;
            if (i == cur) wr(p[i].x - 2, p[i].y - 11, 5, 4, YELLOW);
            wr(p[i].x - (p[i].stun ? 8 : 5), p[i].y - (p[i].stun ? 2 : 5), p[i].stun ? 17 : 11, p[i].stun ? 5 : 11,
               i % 5 == 0 ? YELLOW : i < 5 ? RED : BLUE);
            if (card[i] == 1) wr(p[i].x + 5, p[i].y - 8, 3, 4, YELLOW);
            if (i < 5) wr(p[i].x - 6, p[i].y + 7, en[i] / 15, 2, en[i] > 60 ? WHITE : RED);
        }
        if (chg) wr(p[cur].x - 11, p[cur].y + 10, pw / 2, 3, YELLOW);
        wr(bx - 2, by - 2, 5, 5, air ? DARK : WHITE);
        if (air) wr(bx - 2, by - 2 - (int)(air * (airT - air) * 2.4f / airT), 5, 5, WHITE);

        rect(0, 0, 480, 18, DARK);
        pspDebugScreenSetXY(1, 1);
        pspDebugScreenPrintf("O%c T%c", slideCool ? '-' : '+', rushCool ? '-' : '+');
        pspDebugScreenSetXY(14, 1);
        pspDebugScreenPrintf("RED %d - %d BLUE   %d min  %s", score[0], score[1],
            (half * HALF + clock_) * 45 / HALF,
            state == 2 ? "PAUSED" : state == 3 ? "FULL TIME" : "");
        if (msgT) { pspDebugScreenSetXY(23, 4); pspDebugScreenPrintf("%s", msg); }
        if (state == 2 && half == 1 && !clock_) { pspDebugScreenSetXY(25, 6); pspDebugScreenPrintf("HALF TIME"); }

        rect(192, 217, 96, 55, DARK); /* radar */
        for (int i = 0; i < 10; i++)
            if (!OFF(i)) rect(191 + p[i].x / 5, 215 + p[i].y / 5, 3, 3, i == cur ? YELLOW : i < 5 ? RED : BLUE);
        rect(191 + bx / 5, 215 + by / 5, 3, 3, WHITE);
    } else {
        pspDebugScreenSetXY(26, 8);
        pspDebugScreenPrintf("ARI SOCCER");
        pspDebugScreenSetXY(18, 14);
        pspDebugScreenPrintf("Difficulty: < %s >", level == 0 ? "Easy" : level == 1 ? "Normal" : "Hard");
        pspDebugScreenSetXY(18, 18);
        pspDebugScreenPrintf("Press START to play");
        pspDebugScreenSetXY(2, 26);
        pspDebugScreenPrintf("X pass/press O loft/slide []shoot/help R sprint L switch");
        pspDebugScreenSetXY(19, 29);
        pspDebugScreenPrintf("SELECT: button map");
    }
    if (legend) {
        static const char *rows[] = {
            "BUTTON    ATTACK          DEFENCE",
            "X         Pass            Hold press, x2 push",
            "Square    Shoot           Hold: 2nd player",
            "Circle    Lofted pass     Slide tackle",
            "Triangle  Through pass    Hold: keeper rush",
            "L         -               Switch (cyan mark)",
            "R         Sprint          Sprint",
            "SELECT to close"};
        rect(20, 40, 440, 180, DARK);
        for (int i = 0; i < 8; i++) {
            pspDebugScreenSetXY(5, 7 + i * 2 + (i == 7));
            pspDebugScreenPrintf("%s", rows[i]);
        }
    }
}

int main(void) {
    int th = sceKernelCreateThread("cb", cb_thread, 0x11, 0xFA0, 0, 0);
    if (th >= 0) sceKernelStartThread(th, 0, 0);
    th = sceKernelCreateThread("snd", audio_thread, 0x12, 0x4000, PSP_THREAD_ATTR_USER, 0);
    if (th >= 0) sceKernelStartThread(th, 0, 0);
    pspDebugScreenInit();
    pspDebugScreenSetBackColor(DARK);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    SceCtrlData pad;
    unsigned int old = 0;
    int state = 0; /* 0 menu, 1 play, 2 pause, 3 full time */
    unsigned int prev = sceKernelGetSystemTimeLow(), acc = 0;
    while (1) {
        unsigned int now = sceKernelGetSystemTimeLow();
        acc += now - prev; prev = now;
        if (acc > 66668) acc = 66668;
        while (acc >= 16667) { /* fixed 60 Hz steps */
        acc -= 16667;
        sceCtrlPeekBufferPositive(&pad, 1);
        unsigned int pressed = pad.Buttons & ~old;
        old = pad.Buttons;

        if (pressed & PSP_CTRL_SELECT) legend = !legend;

        if (legend) {
            /* game is frozen while the button map is open */
        } else if (state == 0) {
            if (pressed & PSP_CTRL_LEFT && level > 0) level--;
            if (pressed & PSP_CTRL_RIGHT && level < 2) level++;
            if (pressed & PSP_CTRL_START) {
                score[0] = score[1] = clock_ = half = 0;
                for (int i = 0; i < 10; i++) card[i] = 0;
                kickoff();
                state = 1;
            }
        } else if (pressed & PSP_CTRL_START) {
            state = state == 1 ? 2 : state == 2 ? 1 : 0;
        } else if (state == 1) {
            update(&pad, pressed);
            if (++clock_ >= HALF) {
                if (half == 0) { half = 1; clock_ = 0; kickoff(); state = 2; }
                else { state = 3; snd = 1; }
            }
        }

        }
        if (state != 1 || legend) crowd = 0;
        draw(state);
        sceDisplayWaitVblankStart();
        sceDisplaySetFrameBuf((void *)(0x04000000 + off), 512,
            PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
        off = off ? 0 : 0x88000;
    }
    return 0;
}
