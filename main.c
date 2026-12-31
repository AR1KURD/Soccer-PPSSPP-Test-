#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspaudio.h>
#include "render.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

PSP_MODULE_INFO("AriSoccer", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER);

#define WHITE  0xFFFFFFFF
#define DARK   0xFF202020
#define RED    0xFF2424E0
#define BLUE   0xFFE06020
#define YELLOW 0xFF00FFFF

static int lenSel = 1, sel;
static const int lengths[3] = {3, 5, 10};
#define HALF (lengths[lenSel] * 1800)

typedef struct { float x, y, dx, dy; int wait, stun; } Player;
static Player p[22];
static float bx, by, bvx, bvy;
static int owner, cur, score[2], clock_, half, level = 1, hold;
static int air, slide, slider, tap, chase;
static int xheld, slideCool, rush, rushCool, legend;
static int card[22], dead, taker, deadT, last, pw, airT, bounces, runT, stam, msgT;
static unsigned int chg;
static float spin;
static const char *msg = "";
#define OFF(i) (card[i] > 1)
static int en[22], stop, goalT, dul[16], dn;
static float dux[16], duy[16];
static int wide = 1;
static volatile int snd, crowd; /* snd: 1 whistle, 2 thud, 3 clang */
static const float homeX[11] = {25,80,80,80,80,150,150,150,150,215,215};
static const float homeY[11] = {142,55,110,175,230,55,110,175,230,112,172};

static int exit_cb(int a, int b, void *c) { sceKernelExitGame(); return 0; }
static int cb_thread(SceSize args, void *argp) {
    sceKernelRegisterExitCallback(sceKernelCreateCallback("exit", exit_cb, NULL));
    sceKernelSleepThreadCB();
    return 0;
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

static unsigned int offs;
static int lost;
static int added(void) {
    int m = (lost * 45 + HALF - 1) / HALF;
    return m < 1 ? 1 : m > 5 ? 5 : m;
}

static void kickoff(void) {
    offs = 0;
    for (int i = 0; i < 22; i++) {
        int k = i % 11;
        p[i].x = i < 11 ? homeX[k] : 480 - homeX[k];
        p[i].y = homeY[k];
        p[i].dx = i < 11 ? 1 : -1;
        p[i].dy = 0;
        p[i].wait = p[i].stun = 0;
    }
    bx = 240; by = 142; bvx = bvy = 0; owner = -1; cur = 9; hold = 0;
    air = slide = tap = chase = 0;
    xheld = slideCool = rush = rushCool = 0;
    dead = chg = bounces = runT = msgT = 0; spin = 0; stop = goalT = 0; snd = 1;
    for (int i = 0; i < 22; i++) en[i] = 180;
}

static float dist_f(float x, float y, float a, float b) { return hypotf(a - x, b - y); }

static void move_player(int i, float tx, float ty, float speed) {
    float d = dist_f(p[i].x, p[i].y, tx, ty);
    if (d < 2 || p[i].stun || (dead && i == owner)) return;
    p[i].dx = (tx - p[i].x) / d;
    p[i].dy = (ty - p[i].y) / d;
    p[i].x += p[i].dx * speed;
    p[i].y += p[i].dy * speed;
}

static unsigned int offside(int from) {
    int team = from / 11;
    float a = 0, b = 0, ball = team ? 480 - bx : bx;
    for (int i = (1 - team) * 11; i < (1 - team) * 11 + 11; i++) {
        float x = team ? 480 - p[i].x : p[i].x;
        if (x > a) { b = a; a = x; } else if (x > b) b = x;
    }
    float line = fmaxf(240, fmaxf(b, ball));
    unsigned int m = 0;
    for (int i = team * 11; i < team * 11 + 11; i++)
        if (i != from && (team ? 480 - p[i].x : p[i].x) > line + 4) m |= 1u << i;
    return m;
}

/* Safe kick helper: never dereferences negative owner */
static void kick_safe(int from, float tx, float ty, float power) {
    if (from < 0 || from >= 22) return;
    float d = dist_f(bx, by, tx, ty) + 0.01f;
    bvx = (tx - bx) / d * power;
    bvy = (ty - by) / d * power;
    p[from].wait = 20;
    offs = dead ? 0 : offside(from);
    air = bounces = 0; spin = 0; snd = 2;
    owner = -1;
}

static void kick(float tx, float ty, float power) {
    kick_safe(owner, tx, ty, power);
}

static int nearest(int team, int skip) {
    int best = -1;
    for (int i = team * 11 + 1; i < team * 11 + 11; i++)
        if (i != skip && !OFF(i) &&
            (best < 0 || dist_f(p[i].x, p[i].y, bx, by) < dist_f(p[best].x, p[best].y, bx, by)))
            best = i;
    return best;
}

static int mate(int from) {
    int team = from / 11, best = -1;
    float bestScore = -10000;
    for (int i = team * 11 + 1; i < team * 11 + 11; i++) {
        if (i == from || OFF(i)) continue;
        float ux = p[i].x - p[from].x, uy = p[i].y - p[from].y;
        float d = hypotf(ux, uy) + 0.01f;
        float s = (ux * p[from].dx + uy * p[from].dy) / d * 200 - d;
        if (s > bestScore) { bestScore = s; best = i; }
    }
    return best;
}

/* Safe pass wrapper that guards mate() returning -1 */
static void pass_to_mate(int from, float lead, float power, int loft, int loft_frames, int is_user) {
    if (from < 0 || from >= 22) return;
    int m = mate(from);
    float tx = bx + p[from].dx * 40.0f;
    float ty = by + p[from].dy * 40.0f;
    if (m >= 0) {
        tx = p[m].x + (lead > 0 ? p[m].dx * lead : 0.0f);
        ty = p[m].y + (lead > 0 ? p[m].dy * lead : 0.0f);
    }
    if (tx < 14) tx = 14;
    if (tx > 466) tx = 466;
    if (ty < 24) ty = 24;
    if (ty > 261) ty = 261;
    kick_safe(from, tx, ty, power);
    if (loft) {
        air = airT = loft_frames;
        bounces = 2;
        bvx = (tx - bx) / airT;
        bvy = (ty - by) / airT;
    }
    if (is_user && m >= 0) { cur = m; chase = 1; }
}

static void restart(int team, float x, float y, int gk, const char *text) {
    bx = x; by = y;
    int t = gk ? team * 11 : nearest(team, -1);
    if (t < 0) t = team * 11;
    owner = taker = t; last = team; dead = 1; msg = text; msgT = 120;
    deadT = hold = air = bounces = slide = chase = chg = 0; spin = bvx = bvy = 0;
    p[t].x = x; p[t].y = y; p[t].stun = p[t].wait = 0;
    p[t].dy = y < 40 ? 1 : y > 240 ? -1 : 0;
    p[t].dx = p[t].dy ? 0 : x < 240 ? 1 : -1;
    if (!team && !gk) cur = t;
}

static void foul(int who, int victim, int booked) {
    int team = victim / 11, reds = 0;
    float x = p[victim].x, y = p[victim].y;
    int pen = (team ? x < 80 : x > 400) && y > 70 && y < 214;
    for (int i = who / 11 * 11; i < who / 11 * 11 + 11; i++) reds += OFF(i);
    snd = 1;
    if (booked && who % 11 && reds < 2) card[who]++;
    if (pen) { x = team ? 60 : 420; y = 142; }
    restart(team, x, y, 0, OFF(who) ? "RED CARD!" : pen ? "PENALTY!" : booked ? "FOUL - YELLOW" : "FREE KICK");
    if (pen)
        for (int i = 0; i < 22; i++)
            if (i != taker && i % 11) p[i].x = team ? 110 : 370;
}

static int nextPlayer(void) {
    int n = nearest(0, -1);
    int alt = nearest(0, cur);
    if (n == cur && alt >= 0) return alt;
    return n >= 0 ? n : cur;
}

static void update(SceCtrlData *pad, unsigned int pressed) {
    if (dead || goalT) lost++;
    if (stop) { stop--; return; }
    if (goalT) { if (!--goalT) kickoff(); return; }
    float ai = 1.0f + level * 0.25f;
    if (OFF(cur)) {
        int n = nearest(0, -1);
        cur = n >= 0 ? n : 0;
    }

    /* radial deadzone on analog nub, normalised 8-way D-pad */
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

    if (owner > 0 && owner < 11) cur = owner;
    else if (owner != 0 && (pressed & PSP_CTRL_LTRIGGER)) {
        cur = nextPlayer();
    }

    float sp = 1.6f;
    if ((pad->Buttons & PSP_CTRL_RTRIGGER) && en[cur] > 0 && (mag > 0 || (pad->Buttons & PSP_CTRL_CROSS))) {
        sp = 2.1f; en[cur]--;
    }
    if (owner >= 0) chase = 0;
    if (!(pad->Buttons & PSP_CTRL_CROSS)) xheld = 0;
    else if ((pressed & PSP_CTRL_CROSS) && owner != cur) xheld = 1;
    else if (xheld) xheld++;

    if (xheld > 9 && owner != cur) move_player(cur, bx, by, sp);
    else if (mag > 0) move_player(cur, p[cur].x + ix * 10, p[cur].y + iy * 10, sp * (0.4f + 0.6f * mag));
    else if (chase && owner < 0) move_player(cur, bx, by, sp);

    if (slideCool) slideCool--;
    if (owner >= 11 && (pad->Buttons & PSP_CTRL_TRIANGLE) && !rushCool) {
        if (++rush > 90) { rush = 0; rushCool = 120; }
    } else if (rush) { rush = 0; rushCool = 120; }
    else if (rushCool) rushCool--;

    if (dead && owner == cur && mag > 0) { p[cur].dx = ix; p[cur].dy = iy; }
    if (owner != cur) chg = 0;
    if (owner == cur) {
        if (!chg) {
            chg = pressed & (PSP_CTRL_SQUARE | PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE);
            pw = 0;
            if (!chg && (pressed & PSP_CTRL_CROSS)) {
                pass_to_mate(cur, 0.0f, 5.0f, 0, 0, 1);
            }
        } else if (pad->Buttons & chg) {
            if (pw < 45) pw++;
        } else {
            float f = pw / 45.0f;
            if (pw < 7) { /* feint: wrong-foot close defenders */
                for (int i = 12; i < 22; i++)
                    if (dist_f(p[i].x, p[i].y, bx, by) < 24) p[i].stun = 18;
            } else if (chg & PSP_CTRL_SQUARE) {
                kick(475, 142 + iy * 45 + rand() % 11 - 5, 4 + 4 * f);
                spin = -iy * 0.07f;
            } else if (chg & PSP_CTRL_CIRCLE) {
                pass_to_mate(cur, (f - 0.5f) * 90.0f, 5.0f, 1, 30 + (int)(20 * f), 1);
            } else {
                pass_to_mate(cur, 20.0f + 80.0f * f, 4.0f + 3.0f * f, 0, 0, 1);
                runT = 90;
            }
            chg = 0;
        }
    } else {
        if (pressed & PSP_CTRL_CROSS) {
            /* double tap: push / shirt pull */
            if (!dead && tap && owner >= 11 && owner % 11 && dist_f(p[cur].x, p[cur].y, p[owner].x, p[owner].y) < 18) {
                p[owner].stun = 20;
                if (rand() % 3 == 0) foul(cur, owner, rand() % 3 == 0);
                else if (rand() % 3) {
                    p[owner].wait = 35;
                    bvx = p[cur].dx * 1.5f; bvy = p[cur].dy * 1.5f;
                    owner = -1;
                }
            }
            tap = 14; /* ~230 ms */
        }
        if ((pressed & PSP_CTRL_CIRCLE) && !slide && !slideCool && !p[cur].stun && !dead) { slider = cur; slide = 18; }
    }
    if (tap) tap--;
    if (runT) runT--;
    if (dead && owner != taker) dead = 0;
    if (dead && owner >= 11 && owner < 22 && (owner % 11) && ++deadT > 60) {
        if (bx < 80 && by > 70 && by < 214) kick(5, 118 + rand() % 48, 7);
        else pass_to_mate(owner, 0.0f, 5.0f, 0, 0, 0);
    }
    for (int i = 0; i < 22; i++) if (en[i] < 180 && (clock_ & 1)) en[i]++;
    for (int i = 0; i < 16; i++) if (dul[i]) dul[i]--;
    crowd = bx < 120 || bx > 360 ? 70 : 15;

    if (slide) {
        Player *s = &p[slider];
        s->x += s->dx * 3; s->y += s->dy * 3;
        if (slide % 3 == 0) { dux[dn] = s->x - s->dx * 6; duy[dn] = s->y + 3; dul[dn] = 20; dn = (dn + 1) % 16; }
        if (owner >= 11 && owner % 11 && dist_f(s->x, s->y, p[owner].x, p[owner].y) < 11 &&
            dist_f(s->x, s->y, bx, by) >= 9) { foul(slider, owner, 1); return; }
        if (!air && (owner < 0 || (owner >= 11 && owner % 11)) && dist_f(s->x, s->y, bx, by) < 11) {
            if (owner >= 0) { p[owner].stun = 30; p[owner].wait = 40; }
            owner = -1;
            bvx = s->dx * 3.5f; bvy = s->dy * 3.5f;
        }
        if (--slide == 0) { s->stun = 30; slideCool = 60; }
    }

    for (int i = 0; i < 22; i++) {
        int team = i / 11, k = i % 11;
        if (OFF(i)) { p[i].x = -50; continue; }
        if (p[i].wait) p[i].wait--;
        if (p[i].stun) p[i].stun--;
        if (k == 0) {
            float ty = by < 115 ? 115 : by > 169 ? 169 : by;
            if (!team && rush) move_player(i, bx, by, 2.0f);
            else move_player(i, team ? 455 : 25, ty, team ? ai : 1.4f);
        } else if (i != cur) {
            float s = team ? ai : 1.25f;
            if (team && i == owner && !dead) {
                move_player(i, 10, 142, s);
                if (p[i].x < 140 && rand() % 20 == 0) kick(5, 120 + rand() % 45, 6);
                else if (dist_f(p[i].x, p[i].y, p[cur].x, p[cur].y) < 22 && rand() % 30 == 0) {
                    pass_to_mate(i, 0.0f, 5.0f, 0, 0, 0);
                }
            } else if (i == nearest(team, -1) && (owner < 0 || (team && owner < 11))) {
                move_player(i, bx, by, s);
            } else if (!team && owner >= 11 && (pad->Buttons & PSP_CTRL_SQUARE) && i == nearest(0, cur) && en[i]) {
                en[i]--;
                if (dist_f(p[i].x, p[i].y, bx, by) > 35)
                    move_player(i, bx - (bx - 10) * 0.15f, by + (142 - by) * 0.15f, 1.9f);
                else move_player(i, bx, by, 1.8f);
            } else if (!team && runT) {
                move_player(i, k > 8 ? p[i].x + 80 : bx + 40, p[i].y, 1.7f);
            } else {
                float hx = team ? 480 - homeX[k] : homeX[k];
                move_player(i, hx + (bx - 240) * 0.5f, homeY[k] + (by - 142) * 0.25f, s);
            }
        }
        if (dead && k && team != owner / 11 && dist_f(p[i].x, p[i].y, bx, by) < 35)
            p[i].x = bx < 240 ? bx + 40 : bx - 40;
        if (p[i].x < 14) p[i].x = 14;
        if (p[i].x > 466) p[i].x = 466;
        if (p[i].y < 24) p[i].y = 24;
        if (p[i].y > 261) p[i].y = 261;
    }

    for (int i = 0; i < 22; i++) {
        if (dead || OFF(i) || i == owner || p[i].wait || p[i].stun || air > 6 || (slide && i == slider) ||
            dist_f(p[i].x, p[i].y, bx, by) > (i % 11 ? 8 : 11)) continue;
        if (owner >= 0 && (owner / 11 == i / 11 || owner % 11 == 0 || rand() % 15)) continue;
        if (owner >= 0 && owner < 11 && i >= 11 && rand() % 12 == 0) { foul(i, owner, rand() % 3 == 0); return; }
        if (owner < 0 && i == cur && sp > 2 && hypotf(bvx, bvy) > 2) {
            bvx = p[i].dx * 3.2f; bvy = p[i].dy * 3.2f; p[i].wait = 12; continue;
        }
        if (offs >> i & 1) { restart(!(i / 11), p[i].x, p[i].y, 0, "OFFSIDE"); offs = 0; return; }
        offs = 0;
        if (owner >= 0) p[owner].wait = 30;
        owner = i; hold = 0;
    }

    if (owner >= 0) {
        bx = p[owner].x + p[owner].dx * 7;
        by = p[owner].y + p[owner].dy * 7;
        bvx = bvy = 0;
        if (owner % 11 == 0 && ++hold > 45) {
            pass_to_mate(owner, 0.0f, 6.0f, 0, 0, 0);
        }
    } else {
        bx += bvx; by += bvy;
        bvy += spin; spin *= 0.97f;
        if (air) {
            if (!--air && bounces) { bounces--; air = airT = bounces ? 16 : 10; bvx *= 0.7f; bvy *= 0.7f; }
        } else {
            bvx *= 0.98f; bvy *= 0.98f;
        }
    }

    if (msgT) msgT--;
    if (dead) return;
    if (owner >= 0) last = owner / 11;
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

static void item(int i, int y, const char *t) {
    ui_rect(150, y - 4, 180, 18, i == sel ? 0xE000C0F0 : 0xC0181C22);
    ui_text(162, y, 2, i == sel ? 0xFF000000 : WHITE, t);
}

static const char *names[22] = {
    "OMAR","DILO","REBAZ","SAM","LEO","NOAH","ARAM","ZANA","MAX","KAZ","RUDY",
    "JON","PEDRO","IVAN","LUCA","HUGO","ERIK","MARCO","ADAM","NILS","TEO","BRUNO"
};

/* Name tag over player, safely clipped below top scoreboard */
static void label(int i) {
    int sx, sy;
    char t[20];
    if (i < 0 || i >= 22 || OFF(i) || !render_project(p[i].x, p[i].y, 4.1f, &sx, &sy)) return;
    snprintf(t, sizeof t, "%d %s", i % 11 + 1, names[i]);
    int w = (int)strlen(t) * 8, x = sx - w / 2, y = sy - 10;
    x = x < 4 ? 4 : x > 476 - w ? 476 - w : x;
    y = y < 32 ? 32 : y > 192 ? 192 : y;
    ui_rect(x - 2, y - 2, w + 4, 13, 0xA810141A);
    ui_text(x, y, 2, i < 11 ? YELLOW : WHITE, t);
}

static void draw(int state) {
    static Scene sc;
    for (int i = 0; i < 22; i++) {
        RPlayer *r = &sc.p[i];
        r->x = p[i].x; r->y = p[i].y; r->dx = p[i].dx; r->dy = p[i].dy;
        r->team = i / 11; r->keeper = (i % 11 == 0); r->off = OFF(i);
        r->down = p[i].stun || (slide && i == slider);
        r->dive = (i % 11 == 0) && owner < 0 && fabsf(bvx) > 3 && dist_f(p[i].x, p[i].y, bx, by) < 40;
        r->kick = p[i].wait > 10 && p[i].wait <= 20;
    }
    for (int i = 0; i < 16; i++) { sc.dust[i][0] = dux[i]; sc.dust[i][1] = duy[i]; sc.dlife[i] = dul[i]; }
    sc.bx = bx; sc.by = by; sc.bz = air ? air * (airT - air) * 2.4f / airT : 0;
    sc.cur = cur; sc.next = owner < 0 || owner >= 11 ? nextPlayer() : -1;
    sc.wide = wide; sc.menu = (state == 0);
    render_scene(&sc);

    char t[48];
    if (state) {
        int secs = (half * HALF + (clock_ < HALF ? clock_ : HALF)) * 2700 / HALF;
        label(cur);
        if (owner >= 0 && owner != cur) label(owner);

        /* Broadcast Scoreboard Pill */
        ui_rect(10, 6, 128, 18, 0xE014181F);
        ui_rect(10, 6, 30, 18, 0xF02020D0);
        ui_rect(108, 6, 30, 18, 0xF0A05018);
        ui_text(13, 10, 2, WHITE, "RED");
        snprintf(t, sizeof t, "%d - %d", score[0], score[1]);
        ui_text(50, 10, 2, WHITE, t);
        ui_text(111, 10, 2, WHITE, "BLU");

        ui_rect(140, 6, 62, 18, 0xE014181F);
        snprintf(t, sizeof t, "%02d:%02d", secs / 60, secs % 60);
        ui_text(146, 10, 2, WHITE, t);
        ui_rect(203, 6, 22, 18, 0xE0262C36);
        snprintf(t, sizeof t, "%dH", half + 1);
        ui_text(207, 10, 2, YELLOW, t);

        if (clock_ >= HALF) {
            snprintf(t, sizeof t, "+%d", added());
            ui_rect(226, 6, 24, 18, 0xE81C6E3A);
            ui_text(229, 10, 2, WHITE, t);
        }

        /* Translucent Radar Minimap */
        ui_rect(190, 214, 100, 52, 0x88101810);
        ui_rect(190, 214, 100, 1, 0x90FFFFFF);
        ui_rect(190, 265, 100, 1, 0x90FFFFFF);
        ui_rect(190, 214, 1, 52, 0x90FFFFFF);
        ui_rect(289, 214, 1, 52, 0x90FFFFFF);
        ui_rect(240, 214, 1, 52, 0x80FFFFFF);
        for (int i = 0; i < 22; i++)
            if (!OFF(i))
                ui_rect(190 + (int)(p[i].x / 5), 213 + (int)(p[i].y / 5.4f), 3, 3,
                        i == cur ? YELLOW : i < 11 ? RED : BLUE);
        ui_rect(190 + (int)(bx / 5), 213 + (int)(by / 5.4f), 3, 3, WHITE);

        /* Bottom-Left Player Badge, Stamina & Power Bar */
        ui_rect(10, 232, 108, 36, 0xC012161C);
        snprintf(t, sizeof t, "%d %s", cur % 11 + 1, names[cur]);
        ui_text(15, 237, 2, WHITE, t);
        ui_rect(15, 251, 96, 5, 0xC0202630);
        ui_rect(16, 252, en[cur] * 94 / 180, 3, en[cur] > 60 ? 0xFF40D860 : RED);
        if (chg) {
            ui_rect(15, 258, 96, 7, 0xC0202630);
            ui_rect(16, 259, pw * 94 / 45, 5, pw > 30 ? 0xFF30A0FF : YELLOW);
        }

        if (msgT) {
            int mw = (int)strlen(msg) * 12;
            ui_rect(240 - mw / 2 - 6, 36, mw + 12, 24, 0xC810141C);
            ui_text(240 - mw / 2, 41, 3, YELLOW, msg);
        }
    } else {
        ui_text(142, 30, 5, WHITE, "ARI SOCCER");
        item(0, 90, "KICK OFF");
        item(1, 114, "CONTROLS");
        snprintf(t, sizeof t, "LENGTH < %d MIN >", lengths[lenSel]);
        item(2, 138, t);
        item(3, 162, wide == 0 ? "CAM < WIDE >" : wide == 1 ? "CAM < BROADCAST >" : "CAM < CLOSE >");
    }
    if (state == 2) {
        ui_text(180, 70, 3, WHITE, half == 1 && !clock_ ? "HALF TIME" : " PAUSED");
        item(0, 100, "RESUME");
        item(1, 124, "RESTART");
        item(2, 148, "QUIT TO MENU");
    }
    if (state == 3) ui_text(130, 80, 4, WHITE, "FULL TIME - X");
    if (legend) {
        static const char *rows[] = {
            "X: PASS / HOLD TO PRESS / X2 PUSH",
            "SQUARE: SHOOT / 2ND MAN PRESS",
            "CIRCLE: LOFTED PASS / SLIDE",
            "TRIANGLE: THROUGH / KEEPER RUSH",
            "L: SWITCH PLAYER   R: SPRINT",
            "",
            "PRESS X TO CLOSE"
        };
        ui_rect(20, 50, 440, 170, 0xF0181C22);
        for (int i = 0; i < 7; i++) ui_text(36, 64 + i * 22, 2, i < 6 ? WHITE : YELLOW, rows[i]);
    }
    render_flip();
}

static void new_match(void) {
    score[0] = score[1] = clock_ = half = lost = 0;
    for (int i = 0; i < 22; i++) card[i] = 0;
    kickoff();
}

int main(void) {
    int th = sceKernelCreateThread("cb", cb_thread, 0x11, 0xFA0, 0, 0);
    if (th >= 0) sceKernelStartThread(th, 0, 0);
    th = sceKernelCreateThread("snd", audio_thread, 0x12, 0x4000, PSP_THREAD_ATTR_USER, 0);
    if (th >= 0) sceKernelStartThread(th, 0, 0);
    render_init();
    kickoff();
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    SceCtrlData pad;
    unsigned int old = 0;
    int state = 0; /* 0 menu, 1 play, 2 pause, 3 full time */
    unsigned int prev = sceKernelGetSystemTimeLow(), acc = 0;
    while (1) {
        unsigned int now = sceKernelGetSystemTimeLow();
        acc += now - prev; prev = now;
        if (acc > 66668) acc = 66668;
        while (acc >= 16667) {
            acc -= 16667;
            sceCtrlPeekBufferPositive(&pad, 1);
            unsigned int pressed = pad.Buttons & ~old;
            old = pad.Buttons;

            if (legend) {
                if (pressed & (PSP_CTRL_SELECT | PSP_CTRL_CROSS | PSP_CTRL_CIRCLE | PSP_CTRL_START)) legend = 0;
            } else if (pressed & PSP_CTRL_SELECT) {
                legend = 1;
            } else if (state == 1) {
                if (pressed & PSP_CTRL_START) { state = 2; sel = 0; }
                else {
                    update(&pad, pressed);
                    if (++clock_ >= HALF + added() * HALF / 45) {
                        sel = 0;
                        if (half == 0) { half = 1; clock_ = lost = 0; kickoff(); state = 2; }
                        else { state = 3; snd = 1; }
                    }
                }
            } else {
                int n = state == 0 ? 4 : 3, ok = !!(pressed & (PSP_CTRL_CROSS | PSP_CTRL_START));
                int turn = !!(pressed & PSP_CTRL_RIGHT) - !!(pressed & PSP_CTRL_LEFT);
                if (pressed & PSP_CTRL_UP) sel = (sel + n - 1) % n;
                if (pressed & PSP_CTRL_DOWN) sel = (sel + 1) % n;
                if (state == 0) {
                    if (sel == 2) lenSel = (lenSel + turn + ok + 3) % 3;
                    else if (sel == 3) wide = (wide + turn + ok + 3) % 3;
                    else if (ok && sel == 1) legend = 1;
                    else if (ok) { new_match(); state = 1; }
                } else if (state == 2 && ok) {
                    if (sel == 1) new_match();
                    state = sel == 2 ? 0 : 1;
                    if (sel == 2) kickoff();
                    sel = 0;
                } else if (state == 3 && ok) { kickoff(); state = 0; sel = 0; }
            }
        }
        if (state != 1 || legend) crowd = 0;
        draw(state);
    }
    return 0;
}
