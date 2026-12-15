/* batgauge.c: see batgauge.h. */
#include "batgauge.h"

typedef struct { int mv, pct; } pt_t;
/* Voltage in use (screen off, music, Wi-Fi), from a logged discharge of the test unit: 7 h at a steady load from 100 % to 3.63 V.
 * The log stops there. 3.63 V is taken as 10 %, and the points below it follow a usual 4.2 V lithium cell. */
static const pt_t DIS[] = {{3350, 0}, {3450, 2}, {3560, 5}, {3630, 10}, {3694, 23}, {3740, 36}, {3776, 48}, {3847, 61}, {3946, 74}, {4063, 88}, {4140, 100}};
/* Voltage while charging, from the charge logged just before. Above CV_MV it no longer says anything: time does. */
static const pt_t CHG[] = {{3500, 0}, {3745, 10}, {3800, 20}, {3835, 30}, {3860, 41}, {3880, 48}, {3898, 53}, {3922, 59}, {3953, 65}, {3986, 70}, {4020, 75}, {4056, 80}, {4092, 84}, {4134, 88}, {4173, 92}, {4184, 94}};
#define CV_MV 4180
#define SCREEN_MV 8                     /* extra drop with the screen on */
#define TAU 120.0                       /* voltage smoothing, seconds */

static double v, last, level;           /* smoothed voltage, time of the last call, level shown (with decimals) */
static int ready, prev_state, saved_pct = -1;

static double lookup(const pt_t *p, int n, double mv)
{
    if (mv <= p[0].mv) return p[0].pct;
    for (int i = 1; i < n; i++)
        if (mv < p[i].mv) return p[i - 1].pct + (mv - p[i - 1].mv) * (p[i].pct - p[i - 1].pct) / (p[i].mv - p[i - 1].mv);
    return p[n - 1].pct;
}
static double target(double mv, int charging)
{
    return charging ? lookup(CHG, (int)(sizeof CHG / sizeof *CHG), mv) : lookup(DIS, (int)(sizeof DIS / sizeof *DIS), mv);
}
int batgauge_level(int mv, int charging) { return (int)(target(mv, charging) + 0.5); }

void batgauge_init(int saved) { ready = 0; saved_pct = saved >= 0 && saved <= 100 ? saved : -1; }

int batgauge_update(double t, int mv, int state, int screen)
{
    if (mv < 2500 || mv > 4500) return ready ? (int)(level + 0.5) : -1;          /* failed reading */
    double x = mv + (screen && state == BG_DISCHARGING ? SCREEN_MV : 0), dt = t - last;
    last = t;
    if (!ready) {
        double est = state == BG_FULL ? 100 : target(x, state == BG_CHARGING || state == BG_HOLD);
        /* the level shown before the shutdown is better than one reading at boot, unless they disagree: charged while off, for instance */
        level = saved_pct >= 0 && est - saved_pct <= 5 && saved_pct - est <= 12 ? saved_pct : est;
        ready = 1;
        v = x;
        prev_state = state;
        return (int)(level + 0.5);
    }
    if (dt < 0) dt = 0;
    if (state != prev_state || dt > 300) v = x;                                 /* cable moved, or back from sleep: start again */
    else v += (x - v) * (dt / (TAU + dt));
    prev_state = state;
    if (dt > 300) dt = 300;
    if (state == BG_FULL) {
        level += dt / 10;
        if (level > 100) level = 100;
    } else if (state == BG_CHARGING) {                                          /* only goes up, 99 % at most before the charger says full */
        double to = v >= CV_MV ? 99 : target(v, 1), step = v >= CV_MV && level >= 93 ? dt / 110 : dt / 40;
        if (to > level) level = to - level > step ? level + step : to;
    } else if (state == BG_DISCHARGING) {                                       /* only goes down, unless it was clearly too low */
        double to = target(v, 0), step = level - to > 5 ? dt / 20 : dt / 90;
        if (to < level) level = level - to > step ? level - step : to;
        else if (to > level + 8) level += dt / 180;
    }
    return (int)(level + 0.5);
}
