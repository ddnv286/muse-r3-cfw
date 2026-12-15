/* pwrlog.h : journal d'energie sur la carte (R3_RESCUE/Diagnostics, seulement si le dossier existe) :
 *   power-events.log : demarrages, arrets, veilles, charge, paliers 75/50/25 % ; une ligne « date | EVENEMENT | cle=valeur ... »
 *   battery.csv      : une mesure par minute, ecrite par paquets de 5
 * L'etat (pwr.state, dans DATA_DIR) survit a l'extinction : un arret sans adieu est reconnu au demarrage suivant. */
#ifndef PWRLOG_H
#define PWRLOG_H
#include <time.h>

enum { PB_OTHER, PB_USB, PB_UNKNOWN };                  /* source d'allumage vue par le circuit d'alimentation (axppoweron_type) */
typedef struct {
    int pct, raw, mv, ma, plugged;                      /* pct < 0: unknown; raw: the kernel's own percentage; ma: absolute value, unreliable */
    int screen, bl, play, wifi, bt, cpu;                /* play : 0 arret, 1 pause, 2 lecture ; cpu : % */
    const char *status, *out, *fmt;
} pl_sample_t;
typedef struct {
    const char *data_dir, *diag_dir, *boot_log, *boot_id, *version;
    int src;                                            /* PB_* */
    int relaunch;                                       /* interface relancee par elle-meme : pas un demarrage */
    double uptime;                                      /* secondes depuis le demarrage du noyau */
} pl_open_t;

void pwrlog_open(const pl_open_t *o, time_t now, double mono, const pl_sample_t *s);
void pwrlog_tick(time_t now, double mono, const pl_sample_t *s);        /* environ toutes les 30 s, et a chaque branchement */
void pwrlog_state(double mono, const pl_sample_t *s);                   /* ecran, lecture... viennent de changer : durees exactes */
void pwrlog_sleep(time_t now, double mono, const pl_sample_t *s, int alarm_s);
void pwrlog_wake(time_t now, double mono, const pl_sample_t *s, double slept, int ok, const char *by);
void pwrlog_exit(time_t now, double mono, const pl_sample_t *s, const char *reason, const char *from);
#endif
