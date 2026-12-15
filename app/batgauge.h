/* batgauge.h: battery level worked out from the voltage.
 * The kernel's own percentage (CW2015 gauge) relies on a model of the original battery. On the test unit, whose battery was replaced, it
 * still said 48 % when about 10 % was left. The current reported by the driver is no help: one value, frozen for hours. */
#ifndef BATGAUGE_H
#define BATGAUGE_H
enum { BG_DISCHARGING, BG_CHARGING, BG_FULL, BG_HOLD };         /* BG_HOLD: cable in but not charging, the level stays */

void batgauge_init(int saved);                                  /* level shown before the last shutdown, -1: unknown */
int  batgauge_update(double t, int mv, int state, int screen);  /* t: seconds, sleep included; returns 0..100, -1 while unknown */
int  batgauge_level(int mv, int charging);                      /* plain table lookup, no smoothing */
#endif
