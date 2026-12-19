/* hsvol.c: see hsvol.h */
#include "hsvol.h"

/* n steps of 8 from v, on the scale 0, 8 ... 120, 127 that headsets use */
static int step(int v, int n)
{
    int k = (n > 0 ? v / 8 : (v + 7) / 8) + n;
    return k <= 0 ? 0 : k >= 16 ? 127 : k * 8;
}
/* the headset told another level: what was asked had an effect */
static void seen(hsvol_t *h, int level)
{
    if (!h->waiting || level == h->base) return;
    if (h->mode == 1) { h->worked = 1; if (level == h->goal) h->waiting = 0; return; }
    if ((level > h->base) == (h->net > 0) && h->net) h->obeys = 1;
    h->waiting = 0;
}
int hsvol_press(hsvol_t *h, int level, int up, uint32_t now)
{
    if (level < 0) { h->waiting = 0; return HSV_KEY; }
    seen(h, level);
    if (h->mode == 1) {
        int from = h->waiting ? h->goal : level, to = step(from, up ? 1 : -1);      /* fast presses: from the level on its way */
        if (to == from) return HSV_END;
        if (!h->waiting) h->base = level;
        h->goal = to; h->waiting = 1; h->t = now;
        return to;
    }
    if (h->mode == 2) return HSV_KEY;
    if (!h->waiting) {
        if (level == (up ? 127 : 0)) return HSV_KEY;        /* nothing to expect */
        h->waiting = 1; h->base = level; h->net = 0; h->t = now;
    }
    h->net += up ? 1 : -1;
    return HSV_KEY;
}
int hsvol_tick(hsvol_t *h, int level, uint32_t now)
{
    if (level < 0) h->waiting = 0;
    seen(h, level);
    if (!h->waiting || now - h->t < (h->mode == 1 ? HSV_SET_MS : HSV_KEY_MS)) return HSV_NONE;
    h->waiting = 0;
    if (h->mode == 1) {
        if (h->worked) return HSV_NONE;
        h->mode = 2;
        return HSV_LOST;
    }
    int to = step(level, h->net);
    if (!h->net || to == level) return HSV_NONE;
    if (h->obeys && (h->net > 0 ? level >= 112 : level <= 15)) return HSV_NONE;     /* it obeys, its scale just stops there */
    h->mode = 1; h->worked = 0;
    h->goal = to; h->waiting = 1; h->t = now;
    return to;
}
