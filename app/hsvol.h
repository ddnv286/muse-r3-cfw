/* hsvol.h: how to change the volume of the headset itself. Two commands exist in AVRCP: a key "one step up / down", which most headsets obey,
 * and "set the volume to N". Some speakers answer "accepted" to the keys and do nothing: those get the second one.
 * Keys first; the other command only after a key that changed nothing, and never without knowing the present level (it would be a jump).
 * Some take neither: they may even tell the level asked, then go back to their own a moment later. The level must hold to count as obeyed.
 * The caller sends what is returned; only hsvol_saved and hsvol_save touch a file. */
#ifndef HSVOL_H
#define HSVOL_H
#include <stdint.h>

enum { HSV_NONE = -1, HSV_KEY = -2, HSV_END = -3, HSV_LOST = -4 };
#define HSV_KEY_MS 600                      /* time left to the headset to tell the effect of a key */
#define HSV_SET_MS 1000                     /* same for a level that was sent */
typedef struct {
    uint8_t mode, waiting, obeys, worked;   /* mode 0: keys, 1: levels, 2: neither works, only its own buttons do */
    uint8_t fails;                          /* mode 1: levels without effect in a row */
    int base, net, goal;                    /* level and steps asked since the first key without effect; level last sent */
    uint32_t t, last;                       /* last: time of the last level sent */
} hsvol_t;                                  /* all zero: new connection */

int hsvol_press(hsvol_t *h, int level, int up, uint32_t now);     /* level: last one told, -1 unknown. HSV_KEY: send the key; HSV_END: already at the end; >= 0: level to send */
int hsvol_tick(hsvol_t *h, int level, uint32_t now);              /* to call while waiting is set. HSV_NONE; >= 0: level to send, the keys had no effect; HSV_LOST: nothing works */

/* connections in a row where the device was given up (0: none), kept in a small text file. At HSV_GIVEUP its buttons are grey from the start */
#define HSV_GIVEUP 2
int  hsvol_saved(const char *file, const char *mac);
void hsvol_save(const char *file, const char *mac, int n);        /* 0: forgotten */
#endif
