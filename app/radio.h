/* radio.h: stations (built in and from the directory), favourites, logos, covers and titles. The addresses were checked on 2026-12-08 (RAPPORT §36). */
#ifndef RADIO_H
#define RADIO_H
#include <stddef.h>
#include "stream.h"

enum { RGRP_PARADISE, RGRP_FRANCE, RGRP_OTHER, RGRP_KEXP, RGRP_NTS, RGRP_N };      /* RGRP_OTHER: directory (never a tile) */
#define RADIO_EXT_MAX 24                         /* stations of the directory kept in memory (favourites included) */
#define RADIO_FAV_MAX 12
#define RADIO_LOGO_PX 248                        /* same size as the covers */

typedef struct {
    const char *id, *name;
    int group, rpchan;                           /* rpchan: Radio Paradise channel number, -1 otherwise */
    const char *url[STREAM_QUALS];               /* from the best to the lightest; NULL: no other */
    const char *qual[STREAM_QUALS];              /* label: "FLAC", "AAC 192" */
} station_t;

void radio_init(void);                           /* loads the favourites (DATA_DIR/radio_fav) */
int  radio_n(void);                              /* number of built-in stations */
const station_t *radio_station(int i);
int  radio_find(const char *id);                 /* -1 if unknown */
/* station of the directory (identifier "rb-<uuid>"): its number, -1 if impossible. playing: station not to overwrite */
int  radio_add_external(const char *uuid, const char *name, const char *url, const char *codec, int bitrate, int playing);
void radio_last_set(int i);                      /* last station listened to (-1: the source is the local music) */
int  radio_last_get(void);                       /* -1 if none */
const char *radio_group_name(int group);

/* Hidden sources (display only, nothing is deleted): bit 1 << group; the bit RGRP_OTHER only hides the "Explore" bar. */
void radio_hidden_set(unsigned mask);
unsigned radio_hidden(void);
int  radio_favs(int *out, int max);              /* indexes of the SHOWN favourites, in order */
int  radio_is_fav(int i);
int  radio_fav_add(int i);                       /* 0 ok, -1 list full */
void radio_fav_remove(int i);
void radio_fav_move(int i, int delta);
int  radio_step(int cur, int delta);             /* next / previous favourite (safe from the audio thread) */

void radio_logo_file(int i, char *out, size_t n);        /* cached 248x248 RGB565 picture (may not exist) */
void radio_logo_request(int i);                  /* prepares the picture in the background (SD card, otherwise Radio Paradise) */
void radio_logo_clear(void);                      /* empties the cache of the downloaded logos */
unsigned radio_logo_rev(void);                   /* increases when a picture or a title becomes available */

void radio_art_request(const char *url);         /* cover of the current track (Radio Paradise only), in /tmp */
const char *radio_art_file(void);
int  radio_art_ready(const char *url);           /* 1 if the file contains the picture of this address */

/* Current title of the stations that send nothing in the stream (KEXP: the song; NTS: the show), read every 20 s
 * while one of these stations is playing. radio_meta_want(-1): nothing to follow any more. rev increases at each change. */
void radio_meta_want(int i);
int  radio_meta_get(int i, char *title, size_t n, char *art, size_t an, unsigned *rev);     /* 1 if the station is followed */

void radio_np_refresh(int i);                    /* current title of a Radio Paradise channel, if the last one is out of date */
int  radio_np_text(int i, char *out, size_t n);  /* "Artist - Title", 0 if unknown */

typedef struct { long at; char sid[44], station[64], artist[96], title[128]; } rtitle_t;
void radio_hist_add(int station, const char *artist, const char *title);      /* titles heard since power-on */
int  radio_hist(int station, rtitle_t *out, int max);                         /* most recent first */
/* "Marked" titles: DATA_DIR/radio_liked */
int  radio_is_liked(const char *artist, const char *title);
int  radio_like_toggle(int station, const char *artist, const char *title);   /* 1 added, 0 removed, -1 failure */
int  radio_liked_n(void);
int  radio_liked_get(int k, rtitle_t *out);      /* 0 = the most recent; 1 if k exists */
void radio_liked_remove(int k);
#endif
