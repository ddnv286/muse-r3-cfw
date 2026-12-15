/* dsp.h: ReplayGain + 5-band equalizer (milestone 4). No processing as long as everything is neutral (bit-perfect path). */
#ifndef DSP_H
#define DSP_H
#include <stdint.h>

#define EQ_NB 5                                  /* bands: 60, 230, 910, 3600, 14000 Hz */
#define EQ_N 6                                   /* sliders: [0] = preamplifier, [1..5] = bands */
#define EQ_MAX_DB 12
enum { RG_OFF = 0, RG_TRACK = 1, RG_ALBUM = 2 };
enum { EQ_FLAT, EQ_POP, EQ_ROCK, EQ_JAZZ, EQ_CLASSIC, EQ_DANCE, EQ_BLUES, EQ_VOICE, EQ_CUSTOM, EQ_NPRESETS };

typedef struct {                                 /* ReplayGain of a track (dB and linear peak); has_*: tag present */
    int has_t, has_a;
    float tgain, again, tpeak, apeak;
} rg_t;

extern const char *const EQ_PRESET_NAME[EQ_NPRESETS];
extern const int EQ_BAND_HZ[EQ_NB];
void dsp_eq_preset_gains(int preset, int g[EQ_N]);          /* values (whole dB) of a preset; EQ_CUSTOM: the saved values */

/* settings (UI thread, protected by a mutex) */
void dsp_set_rg_mode(int mode);
int  dsp_get_rg_mode(void);
void dsp_set_eq(int on, int preset, const int custom[EQ_N]);
void dsp_get_eq(int *on, int *preset, int custom[EQ_N]);
/* magic equalizer: chooses the preset by itself from the genre of the track (no known genre: equalizer off) */
int  dsp_genre_preset(const char *genre);                    /* preset matching a genre, -1 if none */
int  dsp_magic_get(void);
void dsp_magic_set(int on);                                  /* on: saves the manual setting; off: restores it */
void dsp_magic_drop(void);                                   /* manual setting: the magic equalizer stops, without restoring anything */
void dsp_magic_state(int *man_on, int *man_pre);             /* saved manual setting (backup) */
void dsp_magic_load(int magic, int man_on, int man_pre);     /* restored at startup (after dsp_set_eq) */
int  dsp_magic_apply(const char *genre);                     /* applies if the magic equalizer is active; returns the preset, -1: equalizer off */
/* gain applied to the current track (dB) for display; 0 if neutral */
float dsp_current_gain_db(void);

/* audio thread */
void rg_probe(const char *path, int fmt, rg_t *rg);          /* FLAC / MP3 tags; rg empty if missing */
void dsp_track_open(const rg_t *rg);                         /* new track: sets the ReplayGain gain */
int  dsp_active(void);                                       /* 1 if some processing is active */
void dsp_process(int *buf, unsigned frames, unsigned rate);  /* stereo S24_LE in a 32-bit container, in place */
void dsp_reset(void);                                        /* resets the states of the filters (seek, track change) */
#endif
