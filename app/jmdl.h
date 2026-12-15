/* jmdl.h: download to the card of Jamendo tracks (Jamendo/Artist/Album/NN - Title.flac, with tags and
 * cover; only those whose artist allows it, TRF_DL) and of tracks of a DLNA server (Réseau/Artist/Album/..., the
 * file as it is). One thread works; nothing here blocks the caller. */
#ifndef JMDL_H
#define JMDL_H
#include "app.h"

#define DL_ROOT "/mnt/sd_0/Jamendo"
#ifndef NET_ROOT
#define NET_ROOT "/mnt/sd_0/Réseau"
#endif

void dl_set_dir(const char *rel);                         /* folder relative to the card (Jamendo by default); three levels at most */
void dl_get_dir(char *out, size_t n);
typedef struct { int active, done, total, failed, pct; char title[96]; } dlstat_t;

int  dl_add(const lib_t *l, const int *idx, int n);       /* returns the number of tracks queued */
void dl_status(dlstat_t *s);
void dl_cancel(void);                                     /* gives up the queue; the current file is deleted */
void dl_stop_wait(void);                                  /* before unmounting the card: cancels and waits */
int  dl_take_finished(void);                              /* once the queue is empty: number of files added */
const char *dl_error(void);                               /* last failure, to show once, or NULL */
/* 0: not on the card; 1: queued or in progress; 2: already on the card */
int  dl_state(const lib_t *l, int i);
/* downloaded copy of a Navidrome or DLNA track: 1 and its path if it is on the card */
int  dl_card_path(const otrack_t *o, char *out, size_t n);
#endif
