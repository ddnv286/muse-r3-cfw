/* hsvol.h: how to change the volume of the headset itself. Two commands exist in AVRCP: a key "one step up / down", which most headsets obey,
 * and "set the volume to N". Some speakers answer "accepted" to the keys and do nothing: those get the second one.
 * Keys first; the other command only after a key that changed nothing, and never without knowing the present level (it would be a jump).
 * No system call here: the caller sends what is returned. */
#ifndef HSVOL_H
#define HSVOL_H
#include <stdint.h>

enum { HSV_NONE = -1, HSV_KEY = -2, HSV_END = -3, HSV_LOST = -4 };
#define HSV_KEY_MS 600                      /* time left to the headset to tell the effect of a key */
#define HSV_SET_MS 1000                     /* same for a level that was sent */
typedef struct {
    uint8_t mode, waiting, obeys, worked;   /* mode 0: keys, 1: levels, 2: keys, the levels were tried and do nothing either */
    int base, net, goal;                    /* level and steps asked since the first key without effect; level last sent */
    uint32_t t;
} hsvol_t;                                  /* all zero: new connection */

int hsvol_press(hsvol_t *h, int level, int up, uint32_t now);     /* level: last one told, -1 unknown. HSV_KEY: send the key; HSV_END: already at the end; >= 0: level to send */
int hsvol_tick(hsvol_t *h, int level, uint32_t now);              /* to call while waiting is set. HSV_NONE; >= 0: level to send, the keys had no effect; HSV_LOST: nothing works */
#endif
