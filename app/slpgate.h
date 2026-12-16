/* slpgate.h: when deep sleep may start. The delay runs from the last thing that happened (screen, music, cable, button),
 * not from the moment the screen went off: after 20 minutes of music with the screen off, a pause must not mean sleep at once. */
#ifndef SLPGATE_H
#define SLPGATE_H
/* clock including sleep, in seconds. busy: something is going on now; key: last button, headphones included */
static inline double slp_since(double since, double now, int busy, double key) { return busy ? now : key > since ? key : since; }
static inline int slp_due(double since, double now, int min) { return min > 0 && now - since >= min * 60.0; }
#endif
