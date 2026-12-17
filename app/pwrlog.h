/* pwrlog.h: power log on the card (R3_RESCUE/Diagnostics, only if the folder exists):
 *   power-events.log: startups, shutdowns, sleeps, charge, 75/50/25 % milestones; one line "date | EVENT | key=value ..."
 *   battery.csv     : one measurement per minute, written in groups of 5
 * The state (pwr.state, in DATA_DIR) survives the power off: an unclean shutdown is recognized at the next startup. */
#ifndef PWRLOG_H
#define PWRLOG_H
#include <time.h>

enum { PB_OTHER, PB_USB, PB_UNKNOWN };                  /* power-on source seen by the power management chip (axppoweron_type) */
typedef struct {
    int pct, raw, mv, ma, axp, plugged;                 /* pct < 0: unknown; raw: the kernel's own percentage; ma: + into the battery, - out of it;
                                                         * axp: status registers 0x00 and 0x01 of the power chip */
    int screen, bl, play, wifi, bt, cpu;                /* play: 0 stopped, 1 paused, 2 playing; cpu: % */
    const char *status, *out, *fmt;
} pl_sample_t;
typedef struct {
    const char *data_dir, *diag_dir, *boot_log, *boot_id, *version;
    int src;                                            /* PB_* */
    int relaunch;                                       /* interface relaunched by itself: not a startup */
    double uptime;                                      /* seconds since the kernel started */
    const char *relaunch_by;                            /* why the interface relaunched itself (NULL: language_change) */
} pl_open_t;

void pwrlog_open(const pl_open_t *o, time_t now, double mono, const pl_sample_t *s);
void pwrlog_tick(time_t now, double mono, const pl_sample_t *s);        /* about every 30 s, and at each plug or unplug */
void pwrlog_state(double mono, const pl_sample_t *s);                   /* screen, playback... have just changed: exact durations */
void pwrlog_sleep(time_t now, double mono, const pl_sample_t *s, int alarm_s);
void pwrlog_wake(time_t now, double mono, const pl_sample_t *s, double slept, int ok, const char *by);
void pwrlog_exit(time_t now, double mono, const pl_sample_t *s, const char *reason, const char *from);
/* before pwrlog_open: the previous run, as saved. Returns 1 same boot (interface restarted), 0 new boot, -1 nothing saved.
 * reason: how the previous run stopped ("" if the original HiBy interface ran in between: the reason is stale) */
int  pwrlog_peek(const pl_open_t *o, char *reason, size_t n);
void pwrlog_note(time_t now, const char *name, const char *fmt, ...) __attribute__((format(printf, 3, 4)));   /* one line in power-events.log */
#endif
