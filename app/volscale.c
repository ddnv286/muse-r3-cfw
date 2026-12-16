/* volscale.c: see volscale.h */
#include "volscale.h"

/* "High" gain (HDB); "Medium" and "Low" add 12 and 24 (6 and 12 dB) to each value, except to silence */
static const unsigned char HDB[101] = {
    255, 176, 166, 156, 146, 142, 138, 134, 130, 126, 124, 122, 120, 118, 116, 114, 112, 110, 108, 106,
    104, 102, 100,  98,  96,  94,  92,  90,  88,  86,  84,  82,  80,  78,  76,  74,  72,  70,  68,  66,
     64,  62,  60,  58,  56,  55,  54,  53,  52,  51,  50,  49,  48,  47,  46,  45,  44,  43,  42,  41,
     40,  39,  38,  37,  36,  35,  34,  33,  32,  31,  30,  29,  28,  27,  26,  25,  24,  23,  22,  21,
     20,  19,  18,  17,  16,  15,  14,  13,  12,  11,  10,   9,   8,   7,   6,   5,   4,   3,   2,   1, 0};

int vs_att(int gain, int pct)
{
    if (gain < 0 || gain >= VG_N) gain = VG_LOW;
    if (pct <= 0) return 255;
    if (pct > 100) pct = 100;
    return HDB[pct] + 12 * (VG_HIGH - gain);
}
int vs_floor(int gain, int cap)
{
    int f = vs_att(gain, 100);
    return cap > f ? (cap > 255 ? 255 : cap) : f;
}
int vs_max(int gain, int cap)
{
    if (cap >= 255) return 0;
    for (int p = 1; p < 100; p++) if (vs_att(gain, p) <= cap) return p;
    return 100;
}
int vs_att_cap(int gain, int pct, int cap)
{
    if (pct <= 0) return 255;
    int a = vs_att(gain, pct), f = vs_floor(gain, cap);
    return a < f ? f : a;
}
int vs_pct(int gain, int att, int cap)
{
    if (att >= 255) return 0;
    int mx = vs_max(gain, cap), best = mx > 0, bd = 1 << 20;
    for (int p = 1; p <= mx; p++) {
        int d = vs_att_cap(gain, p, cap) - att;
        if (d < 0) d = -d;
        if (d < bd) { bd = d; best = p; }
    }
    return best;
}
int vs_step(int gain, int att, int cap, int n)
{
    int mx = vs_max(gain, cap), p = vs_pct(gain, att, cap) + n;
    return vs_att_cap(gain, p < 0 ? 0 : p > mx ? mx : p, cap);
}

int vs_bt_att(int gain, int pct, int cap)
{
    if (pct <= 0) return 255;
    if (gain < 0 || gain >= VG_N) gain = VG_LOW;
    int a = (vs_att(VG_HIGH, pct) * (4 - gain) + 2) / 4 + (cap > 0 ? cap : 0);
    return a > 254 ? 254 : a;                    /* 255 is silence */
}
int vs_bt_pct(int gain, int att, int cap)
{
    if (att >= 255) return 0;
    int best = 100, bd = 1 << 20;
    for (int p = 100; p > 0; p--) {
        int d = vs_bt_att(gain, p, cap) - att;
        if (d < 0) d = -d;
        if (d < bd) { bd = d; best = p; }
    }
    return best;
}
int vs_bt_step(int gain, int att, int cap, int n)
{
    int p = vs_bt_pct(gain, att, cap) + n, a = att;
    for (; n; p += n < 0 ? -1 : 1) {             /* several % can share the same level: go on to the next one */
        a = vs_bt_att(gain, p < 0 ? 0 : p > 100 ? 100 : p, cap);
        if (a != att || p <= 0 || p >= 100) break;
    }
    return a;
}
