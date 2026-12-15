/* reach.h: does the server of a Navidrome or DLNA track answer? Short connection try (5 s at most) in a separate thread,
 * answer kept for one minute. Used to skip or grey out unreachable tracks without waiting for playback to give up. */
#ifndef REACH_H
#define REACH_H
void     reach_ask(const char *trkpath);          /* "nv:…" or "dl:…"; does not block */
int      reach_state(const char *trkpath);        /* 1 answers, 0 does not answer, -1 not known (yet) */
unsigned reach_rev(void);                         /* changes at each answer received */
void reach_reset(void);                  /* the way to the servers changed (WireGuard) */
#endif
