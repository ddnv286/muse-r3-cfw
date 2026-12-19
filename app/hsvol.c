/* hsvol.c: see hsvol.h */
#include "hsvol.h"
#include <stdio.h>
#include <string.h>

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
    if (h->mode == 1) {
        int lo = h->base < h->goal ? h->base : h->goal, hi = h->base < h->goal ? h->goal : h->base;
        if (level < lo || level > hi) h->waiting = 0;                   /* changed on the headset itself meanwhile */
        else if (h->worked && level == h->goal) h->waiting = h->fails = 0;
        return;                                                         /* not proven yet: hsvol_tick looks again at the end of the delay */
    }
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
        if (!h->waiting || h->worked) h->t = now;                           /* not proven yet: pressing on does not put the verdict off */
        h->goal = to; h->waiting = 1; h->last = now;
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
    if (h->mode == 1 && h->goal != h->base && level != h->base && now - h->last < HSV_SET_MS) return HSV_NONE;      /* moved: will it hold? */
    h->waiting = 0;
    if (h->mode == 1) {
        if (h->goal == h->base) return HSV_NONE;                            /* + then -: says nothing */
        if (level != h->base) { h->worked = 1; h->fails = 0; return HSV_NONE; }
        if (++h->fails < 2 && h->worked) return HSV_NONE;                   /* it did obey: one lost command is not enough */
        h->mode = 2;
        return HSV_LOST;
    }
    int to = step(level, h->net);
    if (!h->net || to == level) return HSV_NONE;
    if (h->obeys && (h->net > 0 ? level >= 112 : level <= 15)) return HSV_NONE;     /* it obeys, its scale just stops there */
    h->mode = 1; h->worked = h->fails = 0;
    h->goal = to; h->waiting = 1; h->t = h->last = now;
    return to;
}

#define KEEP 16                         /* devices kept in the file */
static int load(const char *file, char mac[KEEP][18], int *n)
{
    FILE *f = fopen(file, "re");
    char l[80];
    int k = 0;
    if (!f) return 0;
    while (k < KEEP && fgets(l, sizeof l, f)) if (sscanf(l, "%17s %d", mac[k], &n[k]) == 2 && strlen(mac[k]) == 17 && n[k] > 0) k++;
    fclose(f);
    return k;
}
int hsvol_saved(const char *file, const char *mac)
{
    char m[KEEP][18];
    int n[KEEP], k = load(file, m, n);
    for (int i = 0; i < k; i++) if (!strcmp(m[i], mac)) return n[i];
    return 0;
}
void hsvol_save(const char *file, const char *mac, int v)
{
    char m[KEEP][18], tmp[160];
    int n[KEEP], k = load(file, m, n), left = 0;
    for (int i = 0; i < k; i++) left += strcmp(m[i], mac) != 0;
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    FILE *f = fopen(tmp, "we");
    if (!f) return;
    for (int i = 0; i < k; i++) {
        if (!strcmp(m[i], mac)) continue;
        if (left-- >= KEEP) continue;                                       /* full: the oldest goes */
        fprintf(f, "%s %d\n", m[i], n[i]);
    }
    if (v > 0) fprintf(f, "%s %d\n", mac, v);
    int bad = ferror(f);
    if (fclose(f) || bad) remove(tmp); else rename(tmp, file);
}
