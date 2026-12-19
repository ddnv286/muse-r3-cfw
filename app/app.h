/* app.h: shared interfaces of the V1 application (HiBy R3) */
#ifndef APP_H
#define APP_H
#include <stdint.h>
#include <time.h>
#include <stddef.h>

#define DATA_DIR  "/data/hibyui"        /* index, covers, settings: the only place written to (with /tmp) */
#define INDEX_FILE DATA_DIR "/index.bin"
#define BAT_FILE   DATA_DIR "/battery.pct"
#define COVER_DIR  DATA_DIR "/cov"
#define THUMB_DIR  DATA_DIR "/th"
#define TH_PX      52                    /* list thumbnail: 52x52 RGB565 (5.4 KB), reduced to 40 on display when needed */
#define MAX_THUMBS 400
/* identity: M.U.S.E. is a personal derivative of Tierce CF (kjostuff). Three separate numbers: M.U.S.E. version
 * (MAJOR.MINOR.PATCH), build number (sequence of the images tried on the device) and version of the Tierce CF
 * the code comes from. The paths (/data/hibyui, /usr/bin/hibyui) and the "#TIERCE:" tag of the playlists keep
 * their names: changing them would lose the existing settings and playlists. */
#define HIBYUI_NAME    "M.U.S.E."
#define HIBYUI_VERSION "0.2.0"
#define HIBYUI_BUILD_NO "019"
#define HIBYUI_UPSTREAM "Tierce CF 3.9.0"
#define COVER_PX   248                   /* cached cover: 248x248 RGB565 (123 KB) */

void L(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
double mono(void);

/* ================================================================ library */
enum { FMT_NONE = 0, FMT_FLAC = 1, FMT_MP3 = 2, FMT_WAV = 3,
       FMT_ALAC = 4, FMT_AAC = 5, FMT_VORBIS = 6, FMT_OPUS = 7, FMT_WMA = 8, FMT_APE = 9, FMT_AIFF = 10, FMT_DSD = 11 };   /* 4..11: FFmpeg (ffdec.c) */
int fmt_by_ext(const char *name);          /* FMT_* from the extension (FMT_AAC = "to be decided by the probe" for m4a/mp4); 0 if unknown */
int fmt_is_ff(int fmt);                    /* 1: decoded by FFmpeg */

typedef struct {
    uint32_t path, title, artist, album, aartist, genre; /* offsets in pool (0 = empty string) */
    uint32_t dir, dur_ms, rate, mtime, size;
    uint16_t trackno, disc, year;
    uint8_t fmt, bits, ch, pad;
} track_t;

typedef struct { uint32_t path, name; int32_t parent; } dir_t;
typedef struct { uint32_t name; int a0, na, ntr; } art_t;               /* a0,na: range in albs */
typedef struct { uint32_t name, artist; int t0, nt, multi; } alb_t;      /* t0,nt: range in alb_tracks; multi: several discs */
typedef struct { uint32_t name; int ga0, nga, ntr; } gen_t;               /* ga0,nga: range in galbs */
typedef struct { uint32_t name, artist; int t0, nt, multi; } galb_t;      /* t0,nt: range in gen_tracks */
typedef struct { int d0, nd, t0, nt, ntotal; } dv_t;                     /* ranges in dv_dirs / dv_trks */

typedef struct lib {
    int refs;
    char *pool; size_t pool_n;
    track_t *tr; int ntr;
    dir_t *dirs; int ndirs;
    /* derived views */
    int *by_title;
    art_t *arts; int narts;
    alb_t *albs; int nalbs;
    int *alb_tracks;
    dv_t *dv; int *dv_dirs, *dv_trks;
    int nroots;
    int *alb_sorted;                               /* albums sorted by title ("Albums" view) */
    gen_t *gens; int ngens;                        /* genres ("Genres" view) */
    galb_t *galbs; int ngalbs;
    int *gen_tracks;                               /* tracks sorted by genre / artist / album */
    int *recent_add; int nrecent;                  /* recently added (decreasing mtime, <= 200) */
    int *by_path;                                  /* tracks sorted by path (lookup of a path) */
} lib_t;

#define LS(l, off) ((l)->pool + (off))

lib_t *lib_load_index(const char *file);
void   lib_ref(lib_t *l);
void   lib_unref(lib_t *l);
const char *lib_basename(const char *p);

/* background scan (low priority thread); the result is published if the library changed */
void   scan_start(const char **roots, int nroots, lib_t *old);
int    scan_progress(int *done);                /* number of files examined; *done=1 when finished */
lib_t *scan_take_result(void);                   /* NULL if nothing new; the caller owns a ref */
int    scan_event_fd(void);
double scan_last_duration(void);

uint32_t lib_sig(const lib_t *l);                /* fingerprint (pool + number of tracks): validates a saved queue index */
void   scan_abort(void);                         /* asks the running scan to stop (no result published) */
int    scan_busy(void);
int  fold_cmp(const char *a, const char *b);     /* comparison ignoring case and accents */
void lib_set_skip_the(int on);                   /* ignore a leading "The" when sorting (artists, albums, titles) */
int  lib_get_skip_the(void);
void lib_rebuild_views(lib_t *l);                /* after a change of the option: UI thread only */
int  lib_find_path(const lib_t *l, const char *path);   /* track index or -1 */

/* Online tracks (Jamendo). They live in small "partial" libraries (no views, no folders), so the
 * queue handles them like the others. path = "jm:<number>", genre = address of the cover, aartist = address of the
 * track page (attribution), pad = flags, mtime = album number. */
#define TRF_DL 1                                 /* the artist allows the download */
#define TRF_STAR 2                               /* favourite on the Navidrome server */
static inline int lib_is_online(const char *path) { return path[2] == ':' && ((path[0] == 'j' && path[1] == 'm') || (path[0] == 'a' && path[1] == 'u') || (path[0] == 'd' && path[1] == 'l') || (path[0] == 'n' && path[1] == 'v')); }   /* "jm:" Jamendo, "au:" Audius, "dl:" DLNA, "nv:" Navidrome */
typedef struct { const char *path, *title, *artist, *album, *cover, *page; uint32_t dur_ms, album_id; int trackno, year, flags; } otrack_t;
lib_t *lib_online(const otrack_t *v, int n);
/* downloadable: Jamendo if the artist allows it; a track from a server of the local network always is */
static inline int trk_can_dl(const char *path, int flags) { return lib_is_online(path) && ((flags & TRF_DL) || path[0] == 'd'); }
/* partial library: the tracks ia[] of a, then the tracks ib[] of b, copied in that order (indexes 0..na+nb-1) */
lib_t *lib_compose(const lib_t *a, const int *ia, int na, const lib_t *b, const int *ib, int nb);
/* Play queue as text (paths, and records of the online tracks): it survives an index change and works with Jamendo.
 * qtext_load returns the library to use (a reference to release), the indexes and ranks, and the new place of
 * *qpos; NULL if the current track (cur) is not in it. */
int    qtext_save(const char *file, const lib_t *l, const int *idx, const int *rank, int n);
lib_t *qtext_load(const char *file, lib_t *main, const char *cur, int *qpos, int **idx, int **rank, int *n);
int  lib_az_rank(const char *name);              /* 0 = digits, 1..26 = A..Z, 27 = other scripts */
char lib_initial(const char *name);              /* 'A'..'Z' or '#', depending on the sort key */

/* search: words separated by spaces, all required; case and accents ignored; word starts first */
#define SEARCH_MAX_ART 30
#define SEARCH_MAX_ALB 50
#define SEARCH_MAX_TRK 200
typedef struct { int *art, *alb, *trk; int nart, nalb, ntrk, ntrk_total; } search_t;
void lib_search(const lib_t *l, const char *query, search_t *r);
int  lib_match(const char *query, const char *a, const char *b);   /* 1: every word of the query is found in a (and b); case and accents ignored */
void search_free(search_t *r);

/* M3U/M3U8 playlists (reading) and history of the played tracks */
typedef struct { char name[96], path[320]; int n; } pl_info_t;
int  pl_list(const lib_t *l, const char *dir, pl_info_t **out);          /* malloc; returns the count, sorted by name */
/* A playlist may also hold server tracks (Navidrome "nv:", DLNA "dl:"): a "#TIERCE:" line carries their
 * information, the next line their path; another player ignores these entries. `card` gives the downloaded copy of a track. */
typedef int (*pl_card_t)(const otrack_t *o, char *out, size_t n);
/* content of a playlist: library to use (a reference to release; `main` if everything is on the card), indexes (malloc), *n */
lib_t *pl_load_lib(lib_t *main, const char *plpath, pl_card_t card, int **idx, int *n);
int  pl_find(const lib_t *main, const char *plpath, const char *trkpath, pl_card_t card);   /* displayed position of the track, or -1 */
int  pl_net_of(const lib_t *main, const char *plpath, int k, char *out, size_t n);   /* "nv:"/"dl:" path of entry k: 0 if it is one */
int  pl_missing(const lib_t *main, const char *plpath, const lib_t *l, const int *idx, int n, pl_card_t card, int *out);
int  pl_eligible(const lib_t *l, const int *idx, int n);                  /* tracks that may go into a playlist */
int  pl_create(const char *dir, const char *name, char *outpath, size_t n);   /* creates an empty <dir>/<name>.m3u8 (folder created if needed); 0 ok */
int  pl_append(const lib_t *l, const char *plpath, const int *idx, int n);    /* adds tracks (relative path when possible + #EXTINF) */
int  pl_remove(const lib_t *l, const char *plpath, int k);                    /* k = position in the displayed list (resolved tracks) */
int  pl_move(const lib_t *l, const char *plpath, int from, int to);
int  pl_rename(const char *plpath, const char *newname, char *outpath, size_t n);   /* 0 ok, -2 name already taken */
int  pl_delete(const char *plpath);
void rec_load(void);
void rec_push(const char *path);                /* track being played: head of the list (50 max), writes DATA_DIR/history */
int  rec_resolve(const lib_t *l, int **idx);    /* indexes of known tracks, most recent first (malloc) */

/* ================================================================== covers */
/* asynchronous request: decodes/reduces then writes COVER_DIR/<key>.rgb; notifies cover_event_fd() */
void cover_request(const char *track_path, const char *album, const char *artist);
void cover_cache_name(const char *track_path, const char *album, const char *artist, char *out, size_t n);
void cover_used(const char *cache, time_t mtime); /* cached cover shown: it will be deleted after the others */
void cover_set_max(int mb);                      /* maximum size of the cover cache (MB) */
void cover_clear(void);                          /* empties the cache of covers and thumbnails */
void cover_quiesce(int on);                      /* on=1: refuses requests and waits for the end of the current decoding */
int  cover_event_fd(void);
/* cover_drain_events: bit 0 = current cover ready, bit 1 = list thumbnail ready, bit 2 = large picture finished */
int  cover_drain_events(void);
int  cover_thumb(const char *track_path, const char *album, const char *artist, uint16_t *dst);   /* 1: dst filled; 0: in progress; -1: no cover */
/* large picture (screensaver), RGB565: art=0: JPG / PNG file scaled to the screen (BIG_W x BIG_H); art=1: cover of the
 * local track `path`, BIG_W x BIG_W. Only one at a time: a new request replaces the previous one. */
#define BIG_W 360
#define BIG_H 480
unsigned big_request(int art, const char *path);
int  big_take(unsigned id, uint16_t *dst, size_t bytes);      /* 1: copied; 0: in progress; -1: unreadable or replaced */
void big_cancel(void);
uint16_t *cover_decode(const uint8_t *img, size_t len, int px);     /* JPEG/PNG -> square px x px RGB565 (malloc) or NULL */

/* ===================================================================== audio */
enum { AS_IDLE = 0, AS_PLAYING = 1, AS_PAUSED = 2 };
typedef struct {
    int state, qpos, qlen;
    uint32_t pos_ms, dur_ms;
    int att_alt;                    /* volume of the output not in use (Bluetooth / jacks) */
    int att, att_cap;               /* attenuation 255 = silence; cap = smallest allowed value */
    uint32_t rate; int bits;
    int fmt;                        /* FMT_* of the current track */
    float rg_db;                    /* applied ReplayGain gain (dB), 0 if neutral */
    unsigned xruns, rev;            /* rev increases at each structural change */
    int shuffle, repeat;            /* repeat: 0 no, 1 all, 2 track */
    int locked;                     /* 1 = playback forbidden (USB storage mode) */
    int bt;                         /* 1 = Bluetooth output */
    int outm;                       /* AOUT_*: headphones, line, coaxial */
    int radio;                      /* current station + 1 (0: local music); radio.h */
    int rstate, rqual;              /* SS_* (stream.h) and quality level in use */
    int rsong;                      /* radio: 0 no title, 1 "artist" and "title", 2 title only */
    char art[160];                  /* radio: address of the cover of the track */
    double sleep_at;                /* sleep timer: deadline (clock of mono()), 0 if none */
    char title[160], artist[160], album[160], path[400];
    char err[96];
} astatus_t;

/* wired outputs (never remembered: back to headphones at each start) */
enum { AOUT_PHONES, AOUT_LINE, AOUT_COAX };
void audio_set_out(int m);
int  audio_line_ready(void);         /* a cable is in the 3.5 mm jack */
/* The jack only says "plugged": headphones and a line cable look the same, so each new 3.5 mm cable plays as headphones
 * and a question is due. 2: to be asked now, 1: 3.5 mm cable in use and already asked, 0: no question to show */
int  audio_jack_ask(void);
void audio_jack_asked(void);
void audio_woken(void);              /* after deep sleep: the cable may have been swapped, line output is left and asked again */
int  audio_out_msg(void);            /* 1 line left (cable removed), 2 coaxial or line left (headphones plugged), 3 line left (Vol-); once */
void audio_set_filter(int f);        /* 0 sharp, 1 slow, 2 minimum phase */
int  audio_get_filter(void);
void audio_set_bt_att(int a);                    /* Bluetooth volume kept from the last time; before any connection */
int  audio_init(int start_att, int att_cap, int use_rt);
void audio_shutdown(void);
void audio_play_queue(lib_t *l, const int *idx, int n, int start);   /* copies idx, takes a ref on l */
void audio_set_rq(int mode);                  /* radio quality: 0 Max, 1 High, 2 Saver (from the next time a station starts) */
void audio_play_station(int station);          /* live radio; the local queue is kept */
void audio_radio_leave(void);                  /* back to the local queue, paused */
void audio_set_timer(int seconds);             /* stop with a fade in n seconds; 0: cancel */
void audio_queue_add(lib_t *l, const int *idx, int n, int next);   /* next=1: after the current track, otherwise at the end of the queue */
void audio_queue_remove(int qpos);               /* only the positions after the current track (and the one already open) */
void audio_queue_move(int from, int to);
void audio_queue_clear_next(void);               /* removes everything after the current track */
void audio_toggle(void);
void audio_pause(void);
void audio_resume(void);
void audio_stop(void);
void audio_next(void);
void audio_prev(void);
void audio_jump(int qpos);                       /* plays track qpos of the current queue */
void audio_seek_ms(uint32_t ms);
void audio_vol_step(int steps);     /* +1 = louder (-2 of attenuation) */
void audio_set_gain(int g);          /* volume scale: VG_* (volscale.h) */
int  audio_get_gain(void);
void audio_vol_set(int att);        /* absolute attenuation (bounded by the cap and 255) */
void audio_get_status(astatus_t *s);
void audio_set_shuffle(int on);
void audio_set_repeat(int mode);
void audio_set_cap(int cap);                     /* explicit setting of the cap (smallest attenuation) */
void audio_set_bt_low(int on);                   /* experimental: lower AAC bitrate over Bluetooth */
int  audio_get_bt_low(void);
/* Bluetooth codec forced on the module (copy of the firmware's one, reading /tmp/hibyui_home/bt.conf, RAPPORT §37) */
enum { BTC_AUTO, BTC_SBC, BTC_AAC, BTC_APTX, BTC_LDAC, BTC_LDACHQ, BTC_N };    /* LDACHQ: LDAC locked at the highest bitrate */
void audio_set_bt_codec(int c);
int  audio_get_bt_codec(void);
#define DAC_PORT_OFF 5                                  /* "Output Port Switch": DAC and amplifier powered off, as the driver does before sleep */
int  audio_out_port(void);                    /* wanted "Output Port Switch" from the plugged jack: 2 (3.5 mm) or 3 (2.5 mm) */
int  audio_bt_codec_fell(void);                 /* 1 once if the headphones refused the forced codec (back to automatic) */
const char *audio_bt_codec_name(int c);         /* "SBC", "AAC", "APTX", "LDAC_ABR"; NULL for automatic */
void audio_bt_diag(int *alive, int *att, int *cap, unsigned *frames, int *peak);   /* log: aplay running, volume, frames and peak sent since the last call */
void audio_set_bt(const char *mac);              /* NULL or "": local output (DAC); otherwise address AA:BB:.. of the connected device */
void audio_lock(int on);                         /* on=1: stops playback, closes the files, refuses every command (waits) */
/* restores a paused queue (without opening the PCM); takes a ref on l; idx/rank copied */
void audio_restore(lib_t *l, const int *idx, const int *rank, int n, int qpos, uint32_t pos_ms);
/* copy of the current queue (idx,rank malloc'ed, to be freed by the caller); returns n, *rev = change counter */
int  audio_get_queue(int **idx, int **rank, unsigned *rev, lib_t **l);   /* *l: ref taken (release it with lib_unref) */
unsigned audio_queue_rev(void);                  /* changes at each structural change of the queue */
int  audio_event_fd(void);
void audio_drain_events(void);

/* ===================================================================== system */
typedef struct {
    int valid, cap, mv, ma;              /* cap: % from batgauge.c; ma: + into the battery, - out of it */
    int raw;                             /* % from the kernel, wrong with a replaced battery; for the log only */
    int chip, axp;                       /* charger: 1 charging, 0 not, -1 unreadable; axp: status registers 0x00 and 0x01, for the log */
    int usb_online, ac_online;
    char status[24];                     /* text of the driver (Charging/Discharging/...) */
    char usb_state[16];                  /* android_usb: DISCONNECTED/CONNECTED/CONFIGURED */
    int left_min;                        /* minutes left at the current use (usbchg.h), -1 unknown; set by main.c */
} bat_t;
#define EVT_POWER 1
#define EVT_USB 2
#define EVT_SD_ADD 4
#define EVT_SD_REMOVE 8
#define EVT_INPUT 16                     /* an input device appeared */
typedef struct { long total, free, cached, avail; } mem_t;       /* KB; avail = free + buffers + cache - shared memory (the 3.10 kernel has no MemAvailable) */
void     sys_mem(mem_t *m);
int      sys_drop_caches(void);          /* sync + drop_caches=1: empties the page cache (clean pages); 0 ok */
void     sys_battery(bat_t *b);
int      sys_poweron_src(void);          /* PB_* (pwrlog.h) */
int  sys_light(void);                  /* light of the device: pattern in use (usbchg.h), -1 no such light */
int  sys_light_set(int pattern);       /* 0 ok */
int  sys_axp_reg(unsigned reg);        /* one register of the power chip, read only; -1 unreadable */
int      sys_rtc_alarm(int s);           /* wake from sleep in s seconds; 0: cancel. 0 ok */
int      sys_uevent_open(void);
unsigned sys_uevent_read(int fd);        /* empties the socket; returns a mask of EVT_* */
int      sd_present(void);               /* card detected by the kernel */
int      sd_mounted(void);
int      sd_mount(void);                 /* 0 ok */
int      sd_umount(int lazy);            /* 0 ok */
int      usb_storage_on(void);           /* exposes /dev/mmcblk0 to the host (the SD must be unmounted); 0 ok */
int      usb_storage_off(void);
int      usb_dac_on(void);               /* USB functions = uac_sa (DAC mode) */
int      usb_dac_off(void);              /* USB functions = mass_storage */
void     usb_gadget_init(void);          /* sets the port to storage if nobody did, and makes sure it is enabled */
void     usb_gadget_state(char *b, size_t n);   /* "functions=... enable=... state=..." for the logs */
int      usb_reconnect(void);            /* port off then on again: the host enumerates again (like plugging the cable again); 0 ok */
int      sys_suspend(double *dur);       /* echo mem > /sys/power/state; dur = seconds spent asleep */

typedef struct {
    int att_bt;                                     /* Bluetooth volume (-1: never set); att: jacks */
    int valid, qpos, att, cap, tab, shuffle, repeat, sleep_min, qn, theme, skip_the;
    int tz, ntp_auto, bl;                           /* time zone (index), automatic NTP sync, backlight (-1 = default) */
    int wf_slp;                                     /* turn Wi-Fi off in deep sleep */
    int bt_low;                                     /* lower Bluetooth bitrate (experimental) */
    int wg;                                         /* WireGuard tunnel to Navidrome */
    int btcodec;                                    /* forced Bluetooth codec (BTC_*) */
    int resume;                                     /* resume the last source at startup */
    int rq, nbuf, covmax;                           /* radio: quality (0 Max, 1 High, 2 Saver), buffer (s), cover cache (MB) */
    int dfilter;                                    /* DAC filter (0 sharp, 1 slow, 2 minimum phase) */
    int aoff;                                       /* automatic power off (minutes, 0 = never; -1: never set) */
    int gain;                                       /* volume scale: VG_* (volscale.h) */
    int rhide;                                      /* hidden radio sources (radio.h) */
    int lang;                                       /* interface language (i18n.h) */
    int sv_mode, sv_min;                            /* screensaver: SV_* (ui.h) and delay in minutes */
    char sv_file[160];                              /* chosen picture, empty: all in turn */
    char dldir[64];                                 /* Jamendo download folder, relative to the card */
    long t_known;                                  /* last known time (rounded to the hour): avoids dates in the past after a start */
    int eq_magic, eqm_on, eqm_pre;                  /* magic equalizer (on) and manual setting to restore when it is turned off */
    int rg_mode, eq_on, eq_pre, eq_c[6];             /* ReplayGain (0/1/2), equalizer (on, preset, "Custom" sliders) */
    uint32_t pos_ms, sig;
    char cur[400];
} pstate_t;
long dir_bytes(const char *dir);                  /* size of the files of a folder (without subfolders) */
int  state_save(const pstate_t *s);
int  state_load(pstate_t *s);
int  queue_save(const int *idx, const int *rank, int n, uint32_t sig);
int  queue_load(int **idx, int **rank, uint32_t *sig);   /* malloc; returns n or -1 */

#endif
