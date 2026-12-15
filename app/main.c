/*
 * M.U.S.E. (derive de Tierce CF) : lecteur de musique pour HiBy R3 (X1000). Binaire statique, lance au demarrage par /ui_data/player (ou a la main).
 * Ecritures : /data/hibyui (index, pochettes), /tmp (journal), sysfs retroeclairage ; jamais /dev/mtd*, jamais /ui_data.
 *
 *   hibyui [-r racine]... [-b niveau] [-C plafond] [-s depart] [-T sec] [-t sec] [-R 0|1] [-N] [-f police] [-l journal]
 *     -r  dossier musique (repetable, defaut /mnt/sd_0)      -b  retroeclairage 0..255 (defaut 128)
 *     -C  plafond de volume (attenuation minimale, defaut 90) -s  attenuation de depart (defaut 160 ; 255 = silence)
 *     -T  extinction apres N s d'inactivite (defaut 30)       -t  arret automatique apres N s (defaut : jamais)
 *     -R  priorite temps reel du fil audio (defaut 1)         -N  ne pas analyser la bibliotheque
 * Boutons : Play = lecture/pause, Next/Prev = piste suivante/precedente, Vol+/- = volume (ils agissent ecran eteint).
 * Power : appui court = ecran on/off ; appui long (>= 1 s) = quitter. Quitter remet le volume materiel a 255.
 * Journal : /tmp/hibyui.log
 */
#define _GNU_SOURCE
#include "ui.h"
#include "hang.h"
#include "pwrlog.h"
#include "batgauge.h"
#include "version.h"
#include "jmdl.h"
#include "dsp.h"
#include "net.h"
#include "bt.h"
#include "btcaps.h"
#include "dac.h"
#include "radio.h"
#include "browse.h"
#include "stream.h"
#include "web.h"
#include "jamendo.h"
#include "subsonic.h"
#include "splash.h"
#include "themes.h"
#include "i18n.h"
#include "reach.h"
#include "wgapp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <poll.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <sys/wait.h>

struct ev32 { int32_t sec, usec; uint16_t type, code; int32_t value; };   /* ABI kernel 3.10 */

static FILE *lg;
static volatile sig_atomic_t quit;
static int relaunch;                       /* changement de langue : 1 relancer en pause, 2 relancer et reprendre la lecture */
static int pwr_req;                       /* PW_* demande par un menu ; 0 = signal / fin de test */
static int pwr_dry;                       /* essai : journalise la commande finale sans la lancer */
#define LOG_MAX (512 * 1024)              /* le journal est en RAM (/tmp) : il repart de zero au-dela */
void L(const char *f, ...)
{
    if (!lg) return;
    struct stat st;
    if (!fstat(fileno(lg), &st) && st.st_size > LOG_MAX && ftruncate(fileno(lg), 0)) { /* sans gravite */ }
    va_list a;
    va_start(a, f);
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    fprintf(lg, "[%8.2f] ", t.tv_sec + t.tv_nsec * 1e-9);
    vfprintf(lg, f, a);
    va_end(a);
    fputc('\n', lg);
}
double mono(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}
static uint32_t tick_cb(void) { return (uint32_t)(mono() * 1000.0); }
static void onsig(int s) { (void)s; quit = 1; }
/* tiny_ttf signale "cache not allocated" pour chaque glyphe absent de la police (symboles Play/Pause U+F04B/C
   rendus par la police de repli) : sans gravite, on ne pollue pas le journal. */
static void log_cb(lv_log_level_t l, const char *b) { (void)l; if (lg && !strstr(b, "cache not allocated")) fputs(b, lg); }

static const void *map_font(const char *path, size_t *n)
{
    int fd = open(path, O_RDONLY);
    struct stat st;
    void *d = MAP_FAILED;
    if (fd >= 0 && fstat(fd, &st) == 0) d = mmap(NULL, st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    if (fd >= 0) close(fd);
    if (d == MAP_FAILED) return NULL;
    *n = st.st_size;
    return d;
}
static const void *font_ko;               /* Korean.ttf de HiBy : les deux autres polices n'ont aucun hangul */
static size_t font_ko_n;
static lv_font_t *make_font(const void *d1, size_t n1, const void *d2, size_t n2, int px, int cache, const lv_font_t *symbols)
{
    lv_font_t *a = lv_tiny_ttf_create_data_ex(d1, n1, px, LV_FONT_KERNING_NONE, cache);
    lv_font_t *b = d2 ? lv_tiny_ttf_create_data_ex(d2, n2, px, LV_FONT_KERNING_NONE, cache / 2) : NULL;
    lv_font_t *k = font_ko ? lv_tiny_ttf_create_data_ex(font_ko, font_ko_n, px, LV_FONT_KERNING_NONE, cache / 2) : NULL;
    if (!a) return NULL;
    if (k) k->fallback = symbols;
    if (b) b->fallback = k ? k : symbols;
    a->fallback = b ? b : k ? k : symbols;
    return a;
}
static int opt_bl_set;
static int opt_lang = LANG_DEFAULT;
static int opt_bl = 128, opt_cap = -1, opt_start = 160, opt_idle = 30, opt_tmax, opt_rt = 1, opt_scan = 1, opt_sleep = -1, opt_norestore;
static int opt_autoplay = 1;              /* -A 0 : jamais de lecture automatique (essais) */
static double opt_splash = -1;            /* -L : duree forcee du logo de demarrage (essais) */
static int resume_boot = 1;               /* reglage « Reprendre au demarrage » */
#define DEFAULT_CAP 90
#define FONT_CJK "/usr/resource/fonts/default.otf"
#define FONT_KO  "/usr/resource/fonts/Korean.ttf"
static const char *opt_font = "/usr/resource/fonts/msyh.ttf", *opt_log = "/tmp/hibyui.log";
static const char *roots[8];
static int nroots;

/* ----------------------------------------------------------- retroeclairage */
#define BL "/sys/class/backlight/pwm-backlight.0/brightness"
static int bl_read(void)
{
    char b[16] = "";
    int f = open(BL, O_RDONLY), v = -1;
    if (f >= 0) { if (read(f, b, sizeof b - 1) > 0) v = atoi(b); close(f); }
    return v;
}
static void bl_write(int v)
{
    char b[16];
    int f = open(BL, O_WRONLY), n = snprintf(b, sizeof b, "%d\n", v);
    if (f >= 0) { if (write(f, b, n) < 0) {} close(f); }
}
static int screen_on = 1;
static int fb_blanked, opt_blank;
static int panel_stale;                  /* apres veille / blank : le panneau montre du bruit tant qu'une image n'a pas ete transferee */
static int bl_wait;                      /* retroeclairage differe jusqu'a la 1re image apres reveil */
static unsigned bl_wait_pres;
extern unsigned n_present_g;
static void fb_blank(int on);
static double screen_off_t, last_wake;
static void pl_note(void);
static void saver_off(void);
static double last_act;
static int lock_on;                      /* economiseur montre par Power : l'ecran s'eteint apres l'inactivite habituelle */
static void screen_set(int on)
{
    if (on == screen_on) return;
    screen_on = on;
    if (!on) screen_off_t = mono();
    if (on && fb_blanked) { fb_blank(0); panel_stale = 1; }   /* controleur LCD d'abord, puis retroeclairage */
    if (on && panel_stale) { bl_wait = 1; bl_wait_pres = n_present_g; }   /* [V] bruit visible si on allume avant la 1re image */
    else bl_write(on ? opt_bl : 0);
    if (!on) { bl_wait = 0; ui_power_close(); saver_off(); }      /* pas de menu d'arret oublie sous le doigt au reveil */
    if (!on && opt_blank) fb_blank(1);
    if (on) ui_wake();
    pl_note();
    L("ecran %s", on ? "allume" : "eteint");
}
/* Ecran eteint : seule une pression courte sur Power le rallume (wake). Toucher, autres boutons et
 * evenements ne le rallument pas ; activity() ne fait que repousser l'extinction automatique. */
static void activity(void)
{
    if (screen_on) last_act = mono();
}
static void wake(void)
{
    last_act = mono();
    ui_saver_stop();                 /* ce qui rallume l'ecran (invite USB, menu d'arret) doit etre vu */
    screen_set(1);
}

/* -------------------------------------------------------------- framebuffer */
static int fbfd, stride;
static void fb_blank(int on)         /* FBIOBLANK : coupe le controleur LCD (essai d'economie d'energie) */
{
    if (on == fb_blanked) return;
    fb_blanked = on;
    int r = ioctl(fbfd, FBIOBLANK, on ? FB_BLANK_POWERDOWN : FB_BLANK_UNBLANK);
    L("fb %s -> %d", on ? "blank (powerdown)" : "unblank", r);
}
static uint8_t *fbmem;
static struct fb_var_screeninfo vi;
static struct fb_fix_screeninfo fi;
static void fb_pan(void)
{
    struct fb_var_screeninfo v = vi;
    v.xoffset = v.yoffset = 0;
    ioctl(fbfd, FBIOPAN_DISPLAY, &v);
}
/* Ecran de demarrage M.U.S.E. (splash.h : palette de 256 couleurs sur fond uni). Le logo HiBy de l'allumage reste en place : il n'est remplace qu'a l'ecran, ici, quand
 * c'est cette interface qui demarre (l'interface d'origine ne passe jamais par la). Meme rotation de 180 deg que flush_cb. */
#define SPLASH_S      2.0           /* duree minimale a l'ecran */
#define SPLASH_UPTIME 60            /* au-dela, c'est une relance et non un demarrage */
static int splash_show(void)
{
    int ok = 0, fd = open("/dev/fb0", O_RDWR);
    if (fd < 0) return 0;
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    if (!ioctl(fd, FBIOGET_VSCREENINFO, &v) && !ioctl(fd, FBIOGET_FSCREENINFO, &f) && v.bits_per_pixel == 32 && (int)v.xres == SW && (int)v.yres == SH) {
        uint8_t *m = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m != MAP_FAILED) {
            for (int y = 0; y < SH; y++) {
                uint32_t *d = (uint32_t *)(m + (size_t)(SH - 1 - y) * f.line_length) + SW - 1;
                for (int x = 0; x < SW; x++) {
                    int i = x - SPLASH_X, j = y - SPLASH_Y;
                    int in = i >= 0 && i < SPLASH_W && j >= 0 && j < SPLASH_HT;
                    d[-x] = 0xFF000000u | (in ? SPLASH_PAL[SPLASH_IDX[j * SPLASH_W + i]] : SPLASH_BG);
                }
            }
            v.xoffset = v.yoffset = 0;
            ok = !ioctl(fd, FBIOPAN_DISPLAY, &v);
            usleep(40000);                            /* la dalle rate parfois un envoi (§67) : on le refait */
            ioctl(fd, FBIOPAN_DISPLAY, &v);
            munmap(m, f.smem_len);
        }
    }
    close(fd);
    return ok;
}
/* secondes depuis le demarrage du noyau */
static double since_boot(void)
{
    double up = 1e9;
    FILE *p = fopen("/proc/uptime", "r");
    if (p) { if (fscanf(p, "%lf", &up) != 1) up = 1e9; fclose(p); }
    return up;
}
/* Affichage sans dechirure.
 * [V §17] Le panneau est un SLCD pilote par TE : un FBIOPAN_DISPLAY arme un transfert qui demarre au
 * front TE suivant et lit le fb pendant ~8 ms (fin 9.9-23.9 ms apres le pan). Le double tampon par
 * yoffset=480 est ignore par le pilote (yres_virtual reste 480, page 1 jamais affichee). Donc :
 *  - LVGL dessine dans une copie en RAM (shadow, memes coordonnees que le fb : rotation 180 deg deja faite) ;
 *  - present() copie le rectangle modifie vers le fb puis fait UN pan, et seulement si le transfert
 *    precedent est termine (garde PRESENT_GUARD_S apres le dernier pan) : le fb n'est jamais ecrit pendant un transfert.
 * [V §67] Il arrive pourtant que la dalle garde un tiers de la vue precedente alors que le fb est juste (cause inconnue,
 * en aval de la memoire), et qu'un renvoi proche echoue aussi. Un grand changement est donc renvoye, sans recopie,
 * aux delais REPAN_S comptes depuis la derniere image. */
#define PRESENT_GUARD_S 0.026
static const double REPAN_S[] = {0.080, 0.300, 0.900};
#define REPAN_N ((int)(sizeof REPAN_S / sizeof REPAN_S[0]))
static uint8_t *shadow;
static int dx1, dy1, dx2, dy2, dirty;           /* rectangle sale en coordonnees fb (inclusif) */
static double last_pan, repan_at, repan_base; /* repan_at : prochain renvoi de la meme image (0 = aucun) */
static int repan_k;
static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px_map)
{
    int w = lv_area_get_width(a), h = lv_area_get_height(a);
    uint32_t sstride = lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_XRGB8888) / 4;
    const uint32_t *src = (const uint32_t *)px_map;
    int fstride = stride / 4;
    for (int y = 0; y < h; y++) {
        uint32_t *dst = (uint32_t *)shadow + (size_t)(SH - 1 - (a->y1 + y)) * fstride + (SW - 1 - a->x1);
        const uint32_t *s = src + (size_t)y * sstride;
        int x = 0;
        for (; x + 4 <= w; x += 4) {
            uint32_t p0 = s[x], p1 = s[x + 1], p2 = s[x + 2], p3 = s[x + 3];
            dst[-x] = p0; dst[-x - 1] = p1; dst[-x - 2] = p2; dst[-x - 3] = p3;
        }
        for (; x < w; x++) dst[-x] = s[x];
    }
    int fx1 = SW - 1 - a->x2, fx2 = SW - 1 - a->x1, fy1 = SH - 1 - a->y2, fy2 = SH - 1 - a->y1;
    if (!dirty) { dx1 = fx1; dx2 = fx2; dy1 = fy1; dy2 = fy2; dirty = 1; }
    else { if (fx1 < dx1) dx1 = fx1; if (fx2 > dx2) dx2 = fx2; if (fy1 < dy1) dy1 = fy1; if (fy2 > dy2) dy2 = fy2; }
    lv_display_flush_ready(d);
}
/* secondes avant que present() puisse agir (0 = maintenant, <0 = rien a faire) */
static double present_wait(void)
{
    if (!dirty && !repan_at) return -1;
    double w = (dirty ? last_pan + PRESENT_GUARD_S : repan_at) - mono();
    return w > 0 ? w : 0;
}
static unsigned n_present;
unsigned n_present_g;
static void present(void)
{
    if (present_wait() != 0) return;
    if (!dirty) {                                /* renvoi : le fb n'a pas change */
        repan_at = 0;
        if (!fb_blanked) {
            fb_pan(); last_pan = mono();
            if (++repan_k < REPAN_N) repan_at = repan_base + REPAN_S[repan_k];
        }
        return;
    }
    int big = (dx2 - dx1 + 1) * (dy2 - dy1 + 1) >= SW * SH / 4;
    size_t bytes = (size_t)(dx2 - dx1 + 1) * 4;
    for (int y = dy1; y <= dy2; y++) memcpy(fbmem + (size_t)y * stride + dx1 * 4, shadow + (size_t)y * stride + dx1 * 4, bytes);
    dirty = 0;
    fb_pan();
    last_pan = mono();
    if (big || repan_at) { repan_k = 0; repan_base = last_pan; repan_at = repan_base + REPAN_S[0]; }   /* un petit changement qui suit repousse les renvois */
    n_present++;
    n_present_g = n_present;
}


/* ------------------------------------------------------- etat systeme (USB, SD, batterie, veille, persistance) */
enum { U_IDLE, U_PROMPT, U_STORAGE, U_DAC };
static int usb_st, usb_dismissed;
static bat_t bat;
static int fd_uev = -1;
static int sleep_min;                       /* veille profonde (minutes, 0 = jamais) */
static pstate_t pst;                        /* dernier etat ecrit / restaure */
static unsigned saved_qrev = (unsigned)-1;
static double last_save;
static int save_req;
static int opt_rq, opt_nbuf = 4, opt_covmax = 5;       /* reglages « En ligne » */
static char opt_dldir[64] = "Jamendo";
static int user_cap_set;

static void activity(void);
static void screen_set(int on);

static double boottime(void)         /* like mono(), sleep included */
{
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}
static void bat_refresh(void)
{
    static int saved = -2;               /* level in BAT_FILE, -1: none; -2: not read yet */
    if (saved == -2) {
        FILE *f = fopen(BAT_FILE, "re");
        if (!f || fscanf(f, "%d", &saved) != 1) saved = -1;
        if (f) fclose(f);
        batgauge_init(saved);
    }
    sys_battery(&bat);
    bat.raw = bat.cap;
    int cable = bat.usb_online || bat.ac_online;
    int st = !strcmp(bat.status, "Full") ? BG_FULL : !strcmp(bat.status, "Charging") ? BG_CHARGING : cable ? BG_HOLD : BG_DISCHARGING;
    int p = batgauge_update(boottime(), bat.mv, st, screen_on);
    if (p >= 0) {
        bat.cap = p;
        bat.valid = 1;
        if (p != saved) {                /* at most a hundred small writes per charge */
            FILE *f = fopen(BAT_FILE ".tmp", "we");
            if (f) {
                int bad = fprintf(f, "%d\n", p) < 0;
                bad |= fclose(f) != 0;
                if (!bad && !rename(BAT_FILE ".tmp", BAT_FILE)) saved = p;
            }
        }
    }
    ui_battery(&bat);
}

/* ------------------------------------------------------------ journal d'energie (pwrlog.h) et extinction automatique */
#define DIAG_DIR "/mnt/sd_0/R3_RESCUE/Diagnostics"
#define LOW_MV 3350                  /* tension d'arret : sous charge, une batterie Li-ion n'a alors plus que 2 a 3 % */
static int auto_off;                 /* minutes, 0 = jamais */
static const char *pwr_why, *pwr_from;      /* origine d'un arret decide ici (sinon : menu) */
static void sys_cpu(long *busy, long *total);
static const pl_sample_t *pl_now(void)
{
    static pl_sample_t p;
    static char fmt[40];
    static long b0, t0;
    static int cpu;
    astatus_t s;
    audio_get_status(&s);
    long b, t;
    sys_cpu(&b, &t);
    if (t - t0 >= 1000) { cpu = t0 ? (int)(100 * (b - b0) / (t - t0)) : 0; b0 = b; t0 = t; }      /* 10 s au moins */
    const char *e = strrchr(s.path, '.');
    if (s.radio) snprintf(fmt, sizeof fmt, "radio");
    else snprintf(fmt, sizeof fmt, "%.5s-%u-%d", e && !strpbrk(e, "/,\"") ? e + 1 : "?", s.rate, s.bits);
    p = (pl_sample_t){.pct = bat.valid ? bat.cap : -1, .raw = bat.raw, .mv = bat.mv, .ma = bat.ma < 0 ? -bat.ma : bat.ma, .plugged = bat.usb_online || bat.ac_online,
                      .screen = screen_on, .bl = opt_bl, .play = s.state == AS_PLAYING ? 2 : s.state == AS_PAUSED ? 1 : 0,
                      .wifi = net_wifi()->state != WF_OFF, .bt = bt_status()->state == BTS_ON, .cpu = cpu, .status = bat.status, .fmt = fmt,
                      .out = s.bt ? "bluetooth" : s.outm == AOUT_LINE ? "line" : s.outm == AOUT_COAX ? "coax" : "phones"};
    return &p;
}
static void pl_note(void) { pwrlog_state(mono(), pl_now()); }
static void pl_start(int relang)
{
    char id[48] = "?";
    int fd = open("/proc/sys/kernel/random/boot_id", O_RDONLY | O_CLOEXEC);
    ssize_t r = fd >= 0 ? read(fd, id, 36) : -1;
    if (fd >= 0) close(fd);
    if (r == 36) id[36] = 0;
    pl_open_t o = {.data_dir = DATA_DIR, .diag_dir = DIAG_DIR, .boot_log = DIAG_DIR "/boot.log", .boot_id = id, .version = HIBYUI_BUILD_NO "-" HIBYUI_BUILD,
                   .src = sys_poweron_src(), .relaunch = relang != 0, .uptime = boottime()};
    pwrlog_open(&o, time(NULL), mono(), pl_now());
}
static void pl_stop(void)
{
    const char *why = relaunch && !pwr_req ? "ui_restart" : "stopped_by_system", *from = relaunch && !pwr_req ? "language_setting" : "signal";
    if (pwr_why) { why = pwr_why; from = pwr_from; }
    else if (pwr_req == PW_OFF) { why = "user_power_off"; from = "power_menu"; }
    else if (pwr_req == PW_REBOOT) { why = "reboot"; from = "power_menu"; }
    else if (pwr_req == PW_UPDATE) { why = "firmware_update"; from = "settings"; }
    else if (pwr_req == PW_HIBY) { why = "switch_to_hiby"; from = "settings"; }
    pwrlog_exit(time(NULL), mono(), pl_now(), why, from);
}
static void power_off_self(const char *why, const char *from)
{
    L("arret automatique : %s (%s), batterie %d%% %d mV", why, from, bat.cap, bat.mv);
    pwr_why = why; pwr_from = from;
    app_power(PW_OFF);
}
/* batterie presque vide : avertir, puis s'arreter proprement. La jauge seule ne suffit pas (elle peut dire 0 % a tort) : la tension decide */
static void low_battery(void)
{
    static int n, warned = 100;
    if (bat.usb_online || bat.ac_online || !bat.valid) { n = 0; warned = 100; return; }
    int lvl = bat.cap <= 5 ? 5 : bat.cap <= 15 ? 15 : 100;
    if (screen_on && lvl < warned && bat.mv > 2500 && bat.mv < 3700) {
        char b[96];
        warned = lvl;
        snprintf(b, sizeof b, tr("Batterie faible : %d %%"), bat.cap);
        ui_toast(b);
    }
    if (bat.mv <= 2500 || bat.mv >= LOW_MV) { n = 0; return; }
    if (!n && screen_on) ui_toast(tr("Batterie presque vide : extinction"));
    if (++n >= 3 && usb_st == U_IDLE) power_off_self("low_battery", "battery_guard");
}

static void persist(int force)
{
    astatus_t s;
    audio_get_status(&s);
    int *qi = NULL, *qr = NULL;
    unsigned rev = 0;
    lib_t *ql = NULL;
    int n = audio_get_queue(&qi, &qr, &rev, &ql);
    if (ql && n > 0 && rev != saved_qrev) {
        if (queue_save(qi, qr, n, lib_sig(ql)) == 0) { saved_qrev = rev; pst.sig = lib_sig(ql); pst.qn = n; }
        qtext_save(DATA_DIR "/queue.tsv", ql, qi, qr, n);
    }
    if (ql) lib_unref(ql);
    free(qi); free(qr);
    pstate_t p = pst;
    if (s.path[0] && n > 0 && !s.radio) {          /* en radio, on garde la place dans la file locale */
        p.qpos = s.qpos; p.pos_ms = s.pos_ms;
        snprintf(p.cur, sizeof p.cur, "%s", s.path);
    }
    p.att = s.att; p.cap = s.att_cap; p.shuffle = s.shuffle; p.repeat = s.repeat; p.tab = ui_get_tab(); p.sleep_min = sleep_min; p.theme = ui_get_theme(); p.skip_the = lib_get_skip_the();
    { int c[6]; dsp_get_eq(&p.eq_on, &p.eq_pre, c); memcpy(p.eq_c, c, sizeof c); p.rg_mode = dsp_get_rg_mode(); p.eq_magic = dsp_magic_get(); dsp_magic_state(&p.eqm_on, &p.eqm_pre); }
    p.tz = clk_get_tz(); p.ntp_auto = net_get_auto_ntp(); p.bl = opt_bl;
    p.wf_slp = net_get_sleep_off();
    p.bt_low = audio_get_bt_low();
    p.wg = wgapp_on();
    p.btcodec = audio_get_bt_codec();
    p.dfilter = audio_get_filter();
    p.aoff = auto_off;
    p.gain = audio_get_gain();
    p.rhide = (int)radio_hidden();
    p.lang = opt_lang;
    p.resume = resume_boot;
    { const saver_cfg_t *v = ui_saver_cfg(); p.sv_mode = v->mode; p.sv_min = v->min; if (strcmp(p.sv_file, v->file)) snprintf(p.sv_file, sizeof p.sv_file, "%s", v->file); }
    p.rq = opt_rq; p.nbuf = opt_nbuf; p.covmax = opt_covmax;
    if (strcmp(p.dldir, opt_dldir)) snprintf(p.dldir, sizeof p.dldir, "%s", opt_dldir);
    { time_t t = time(NULL); if (clk_valid()) p.t_known = (long)(t - t % 3600); else p.t_known = pst.t_known; }
    p.valid = 1;
    if (!force && !memcmp(&p, &pst, sizeof p)) return;
    if (!force && s.state == AS_PLAYING && 0) return;
    if (state_save(&p) == 0) pst = p;
    last_save = mono();
    save_req = 0;
}

int app_get_bl(void) { return opt_bl; }
void app_set_bl(int v)
{
    if (v < 1) v = 1;
    if (v > 255) v = 255;
    opt_bl = v;
    if (screen_on && !bl_wait) bl_write(v);
    save_req = 1;
}
void app_set_cap(int cap)
{
    audio_set_cap(cap);
    user_cap_set = 1;
    save_req = 1;
    L("reglage : plafond de volume = %d", cap);
}
int app_get_sleep_min(void) { return sleep_min; }
int app_get_auto_off(void) { return auto_off; }
void app_set_auto_off(int m) { auto_off = m; save_req = 1; L("reglage : extinction automatique = %d min", m); }
/* reglages « En ligne » */
int app_get_rq(void) { return opt_rq; }
void app_set_rq(int m) { opt_rq = m < 0 || m > 2 ? 0 : m; audio_set_rq(opt_rq); save_req = 1; L("reglage : qualite des radios = %d", opt_rq); }
int app_get_nbuf(void) { return opt_nbuf; }
void app_set_nbuf(int s) { opt_nbuf = s < 1 ? 1 : s > 30 ? 30 : s; net_buffer_set(opt_nbuf); save_req = 1; L("reglage : tampon reseau = %d s", opt_nbuf); }
int app_get_covmax(void) { return opt_covmax; }
void app_set_covmax(int mb) { opt_covmax = mb < 1 ? 1 : mb > 6 ? 6 : mb; cover_set_max(opt_covmax); save_req = 1; L("reglage : cache de pochettes = %d Mo", opt_covmax); }
void app_get_dldir(char *out, size_t n) { snprintf(out, n, "%s", opt_dldir); }
void app_set_dldir(const char *rel)
{
    dl_set_dir(rel);
    dl_get_dir(opt_dldir, sizeof opt_dldir);          /* le nom nettoye, tel qu'il sera utilise */
    save_req = 1;
    L("reglage : dossier de telechargement Jamendo = %s", opt_dldir);
}
long app_cover_bytes(void) { return dir_bytes(COVER_DIR); }          /* ce que limite le reglage « Cache des pochettes » */
long app_cache_bytes(void) { return dir_bytes(COVER_DIR) + dir_bytes(THUMB_DIR) + dir_bytes(DATA_DIR "/radio"); }
void app_cache_clear(void)
{
    cover_clear();
    radio_logo_clear();
    jm_img_clear();
    L("cache d'images vide");
}
/* langue : les vues sont construites avec leurs textes, on enregistre et le programme se relance lui-meme */
int app_get_lang(void) { return opt_lang; }
void app_set_lang(int l)
{
    if (l < 0 || l >= LANG_N || l == opt_lang) return;
    astatus_t s;
    audio_get_status(&s);
    opt_lang = l;
    relaunch = s.state == AS_PLAYING ? 2 : 1;
    quit = 1;
    L("reglage : langue = %d, relance de l'interface", l);
}
int app_get_resume(void) { return resume_boot; }
void app_set_resume(int on) { resume_boot = on != 0; save_req = 1; L("reglage : reprise au demarrage = %d", resume_boot); }
int app_screen_on(void) { return screen_on; }
void app_save_req(void) { save_req = 1; }
static const char *opt_pldir = "/mnt/sd_0/Playlists";
const char *app_playlist_dir(void) { return opt_pldir; }
void app_set_sleep_min(int m) { sleep_min = m; save_req = 1; L("reglage : veille profonde = %d min", m); }

static const char *scan_roots[8];
static int n_scan_roots;
void app_power(int mode)
{
    if (mode == PW_HIBY) {                      /* le script de demarrage consomme ce fichier : valable une fois */
        int fd = open(DATA_DIR "/force_stock", O_WRONLY | O_CREAT, 0644);
        if (fd < 0) { ui_toast(tr("Impossible d'écrire sur l'appareil")); return; }
        fsync(fd);
        close(fd);
    }
    pwr_req = mode;
    quit = 1;
}
void app_rescan(void)
{
    if (usb_st == U_STORAGE) return;
    if (!sd_mounted() && sd_present()) sd_mount();
    if (!sd_mounted()) { ui_toast(tr("Pas de carte SD")); return; }
    if (scan_busy()) { ui_toast(tr("Analyse déjà en cours")); return; }
    L("rescan demande");
    scan_start(scan_roots, n_scan_roots, ui_lib());
    ui_toast(tr("Analyse de la carte…"));
}

void app_rescan_quiet(void)                  /* apres un telechargement : sans message */
{
    if (usb_st == U_STORAGE || !sd_mounted() || scan_busy()) return;
    L("rescan apres telechargement");
    scan_start(scan_roots, n_scan_roots, ui_lib());
}

static void usb_enter(void)
{
    L("USB : passage en mode stockage");
    ui_usb_prompt(0);
    audio_lock(1);
    persist(1);
    dl_stop_wait();                          /* plus aucun fichier ouvert sur la carte */
    scan_abort();
    for (int i = 0; i < 300 && scan_busy(); i++) usleep(10000);
    cover_quiesce(1);
    if (sd_umount(0) || usb_storage_on()) {
        L("USB : echec du mode stockage (%s)", strerror(errno));
        if (!sd_mounted()) sd_mount();
        cover_quiesce(0);
        audio_lock(0);
        usb_st = U_IDLE; usb_dismissed = 1;
        ui_toast(tr("Mode stockage impossible"));
        return;
    }
    usb_st = U_STORAGE;
    ui_usb_mode(1);
    activity();
}
static void usb_leave(void)
{
    L("USB : sortie du mode stockage");
    usb_storage_off();
    int ok = 0;
    for (int i = 0; i < 10 && !(ok = sd_mount() == 0); i++) usleep(500000);
    cover_quiesce(0);
    audio_lock(0);
    usb_st = U_IDLE;
    ui_usb_mode(0);
    if (ok) {
        scan_start(scan_roots, n_scan_roots, ui_lib());
        ui_toast(tr("Carte SD rétablie, analyse…"));
    } else ui_toast(tr("Carte SD non montée"));
}
static void dac_enter(void)
{
    L("USB : passage en mode DAC");
    ui_usb_prompt(0);
    audio_lock(1);                           /* plus de lecture locale ; les ordres de volume restent acceptes */
    persist(1);
    astatus_t s;
    audio_get_status(&s);
    if (s.att < 90) audio_vol_set(90);       /* le son de l'ordinateur n'est pas normalise : on n'entre jamais plus fort que 90 */
    if (dac_start()) {
        audio_lock(0);
        usb_st = U_IDLE; usb_dismissed = 1;
        ui_toast(tr("Mode DAC impossible"));
        return;
    }
    usb_st = U_DAC;
    ui_dac_mode(1);
    activity();
}
static void dac_leave(void)
{
    L("USB : sortie du mode DAC");
    dac_stop();
    audio_lock(0);
    usb_st = U_IDLE; usb_dismissed = 1;      /* pas de nouvelle invite tant que le cable reste branche */
    ui_dac_mode(0);
}
void app_dac_quit(void) { if (usb_st == U_DAC) dac_leave(); }
void app_usb_choice(int mode)
{
    if (usb_st != U_PROMPT) return;
    if (mode == 2) dac_enter();
    else if (mode) usb_enter();
    else { usb_st = U_IDLE; usb_dismissed = 1; ui_usb_prompt(0); L("USB : ignore (charge seule)"); }
}
static void usb_check(void)
{
    int plugged = bat.usb_online || bat.ac_online;
    int cfg = !strcmp(bat.usb_state, "CONFIGURED");
    if (usb_st == U_IDLE && cfg && !usb_dismissed) {
        usb_st = U_PROMPT;
        ui_usb_prompt(1);
        wake();                                  /* le branchement rallume l'ecran (voulu) */
        L("USB : ordinateur detecte -> invite Stockage");
    } else if (usb_st == U_PROMPT && !plugged) {
        usb_st = U_IDLE;
        ui_usb_prompt(0);
        L("USB : cable retire (invite fermee)");
    } else if (usb_st == U_STORAGE && !plugged) {
        usb_leave();
    } else if (usb_st == U_DAC && !plugged) {
        dac_leave();
    }
    if (!plugged && !cfg) usb_dismissed = 0;
}
static void sd_event(unsigned ev)
{
    if (usb_st == U_STORAGE) return;
    if (ev & EVT_SD_ADD) {
        L("SD : insertion");
        usleep(300000);
        if (sd_mount() == 0) app_rescan(); else ui_toast(tr("Carte SD illisible"));
    }
    if (ev & EVT_SD_REMOVE) {
        L("SD : retrait");
        astatus_t s;
        audio_get_status(&s);
        if (s.state != AS_IDLE) audio_pause();
        scan_abort();
        cover_quiesce(1);
        sd_umount(1);
        cover_quiesce(0);
        ui_toast(tr("Carte SD retirée"));
    }
}

/* ------------------------------------------------------------------ entrees */
static int fd_touch = -1, fd_adc = -1, fd_gpio = -1;
static int tx, ty, tdown, touch_ignore;

static void touch_read(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    int x = tx * (SW - 1) / 360, y = ty * (SH - 1) / 480;     /* tactile brut = repere du boitier [V §12] */
    d->point.x = x < 0 ? 0 : x > SW - 1 ? SW - 1 : x;
    d->point.y = y < 0 ? 0 : y > SH - 1 ? SH - 1 : y;
    d->state = (tdown && !touch_ignore) ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

/* doigt pose sur l'economiseur : LVGL ne le voit pas ; seul un glissement vers le haut compte */
static int sg_on, sg_x, sg_y;                    /* 1 : pose, position pas encore connue ; 2 : suivi */
static void saver_down(void)
{
    if (ui_saver_on() == 2) { touch_ignore = 1; sg_on = 1; }
    else ui_saver_stop();                        /* pas encore affiche : toucher normal, il est annule */
}
static void saver_gest(int up)
{
    if (!sg_on) return;
    if (sg_on == 1) { sg_x = tx; sg_y = ty; sg_on = 2; }
    if (!screen_on || ui_saver_drag(tx - sg_x, ty - sg_y, up) || up) sg_on = 0;
}
static void touch_drain(void)
{
    struct ev32 e;
    while (fd_touch >= 0 && read(fd_touch, &e, sizeof e) == (ssize_t)sizeof e) {
        if (e.type == EV_ABS && e.code == ABS_X) tx = e.value;
        else if (e.type == EV_ABS && e.code == ABS_Y) ty = e.value;
        else if (e.type == EV_KEY && e.code == BTN_TOUCH) {
            if (e.value && ui_swipe_guard()) touch_ignore = 1;    /* contact qui rebondit juste apres un retour par glissement */
            if (e.value && !screen_on) touch_ignore = 1;          /* ecran eteint : le doigt est ignore (ne reveille pas, ne clique pas) */
            if (e.value && screen_on) saver_down();               /* economiseur : le doigt ne sert qu'a le fermer en glissant */
            if (!e.value) { saver_gest(1); touch_ignore = 0; }
            tdown = e.value;
            if (e.value) activity();
        } else if (e.type == EV_SYN) saver_gest(0);               /* position de la trame complete */
    }
}

/* injection tactile pour les tests (FIFO ctl : tap x y | drag x0 y0 x1 y1 ms) : meme chemin que le vrai tactile */
static struct { int on, x0, y0, x1, y1; double t0, dur; } inj;
static void inject_start(int x0, int y0, int x1, int y1, int ms)
{
    inj.on = 1; inj.x0 = x0; inj.y0 = y0; inj.x1 = x1; inj.y1 = y1; inj.t0 = mono(); inj.dur = ms / 1000.0;
    tx = x0; ty = y0; tdown = 1; touch_ignore = !screen_on; if (screen_on) saver_down(); activity();   /* comme le vrai tactile : ecran eteint = doigt ignore */
}
static void inject_step(void)
{
    if (!inj.on) return;
    double p = (mono() - inj.t0) / inj.dur;
    if (p > 1.0) p = 1.0;
    tx = inj.x0 + (int)((inj.x1 - inj.x0) * p);
    ty = inj.y0 + (int)((inj.y1 - inj.y0) * p);
    saver_gest(0);
    if (mono() - inj.t0 > inj.dur + 0.15) { saver_gest(1); tdown = 0; inj.on = 0; }
}

/* Power, ecran eteint : l'economiseur choisi sert d'ecran de verrouillage ; sans lui, l'ecran d'avant revient */
static void saver_off(void)
{
    if (usb_st == U_IDLE) ui_saver_arm(); else ui_saver_stop();
}
static void wake_lock(void)
{
    if (screen_on || usb_st != U_IDLE || !ui_saver_lock()) { wake(); return; }
    last_act = mono();
    lock_on = 1;
    panel_stale = 1;                             /* retroeclairage apres sa 1re image : l'ecran d'avant ne doit pas apparaitre */
    screen_set(1);
}

static int vol_dir, power_down;
static double vol_next, power_t;
static void vol_apply(int dir)
{
    audio_vol_step(dir);
    activity();
    usleep(2000);                    /* laisse le moteur appliquer avant de relire l'etat */
    ui_vol_flash();
}

static void keys_drain(int fd)
{
    struct ev32 e;
    while (fd >= 0 && read(fd, &e, sizeof e) == (ssize_t)sizeof e) {
        if (e.type != EV_KEY || e.value == 2) continue;
        int dn = e.value == 1;
        switch (e.code) {
        case KEY_POWER:
            if (dn) { power_down = 1; power_t = mono(); }
            else if (power_down) {
                power_down = 0;
                if (mono() - power_t < 1.0) { if (screen_on) screen_set(0); else wake_lock(); }
            } else if (!screen_on && mono() - last_wake < 2.0) wake_lock();   /* sortie de veille profonde : seul le relachement peut arriver */
            break;
        case KEY_VOLUMEUP:
        case KEY_VOLUMEDOWN:
            if (dn) {
                vol_dir = e.code == KEY_VOLUMEUP ? 1 : -1;
                vol_apply(vol_dir);
                vol_next = mono() + 0.45;
            } else vol_dir = 0;
            break;
        case KEY_PLAYPAUSE: if (dn) { audio_toggle(); activity(); } break;
        case KEY_NEXTSONG: if (dn) { audio_next(); activity(); } break;
        case KEY_PREVIOUSSONG: if (dn) { audio_prev(); activity(); } break;
        default: break;
        }
    }
}

/* ---------------------------------------------- boutons des ecouteurs */
/* Filaire : /dev/input/event0 (earpods_adc), muet tant que earpods_adc_sw vaut 0.
 * Bluetooth : bluetoothd (AVRCP) cree un clavier virtuel quand le casque se connecte. */
#define WIRE_SW "/sys/devices/platform/earpods_adc.0/earpods_adc/earpods_adc_sw"
static int fd_wire = -1, fd_avrcp = -1, avrcp_tries, seek_dir;
static double avrcp_next, seek_next, seek_end;

static void wire_switch(int on)
{
    int f = open(WIRE_SW, O_WRONLY | O_CLOEXEC);
    const char *v = on ? "on" : "off";                   /* le pilote n'accepte que « on » (relu « 1 ») */
    if (f < 0 || write(f, v, strlen(v)) < 0) L("telecommande filaire : %s", strerror(errno));
    if (f >= 0) close(f);
}
static void avrcp_scan(void)
{
    for (int n = 7; fd_avrcp < 0 && n < 16; n++) {      /* event0 a event6 : l'appareil lui-meme */
        char p[32];
        snprintf(p, sizeof p, "/dev/input/event%d", n);
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        struct input_id id;
        if (!ioctl(fd, EVIOCGID, &id) && id.bustype == BUS_BLUETOOTH) { fd_avrcp = fd; L("telecommande Bluetooth : %s", p); }
        else close(fd);
    }
}
static void remote_seek(int dir)
{
    astatus_t s;
    audio_get_status(&s);
    if (s.state == AS_IDLE || !s.dur_ms) return;        /* radio : rien a avancer */
    long t = (long)s.pos_ms + dir * 10000L;
    if (t < 0) t = 0;
    if (t < (long)s.dur_ms - 1000) audio_seek_ms((uint32_t)t);
}
static void remote_drain(int *fd, const char *src)
{
    struct ev32 e;
    ssize_t r = 0;
    while (*fd >= 0 && (r = read(*fd, &e, sizeof e)) == (ssize_t)sizeof e) {
        if (e.type != EV_KEY || e.value == 2) continue;
        int dn = e.value == 1;
        L("%s : touche %d %s", src, e.code, dn ? "enfoncee" : "relachee");
        switch (e.code) {
        case KEY_PLAYPAUSE:
        case KEY_PLAYCD:                                 /* des casques (Jabra) envoient « lecture » aussi pour mettre en pause */
        case KEY_PLAY: if (dn) audio_toggle(); break;
        case KEY_PAUSECD:
        case KEY_PAUSE:
        case KEY_STOPCD: if (dn) audio_pause(); break;
        case KEY_NEXTSONG: if (dn) audio_next(); break;
        case KEY_PREVIOUSSONG: if (dn) audio_prev(); break;
        case KEY_FASTFORWARD:
        case KEY_REWIND:                                 /* 10 s, repete tant que le bouton est tenu */
            if (dn) { seek_dir = e.code == KEY_FASTFORWARD ? 1 : -1; remote_seek(seek_dir); seek_next = mono() + 0.6; seek_end = mono() + 20; }
            else seek_dir = 0;
            break;
        case KEY_VOLUMEUP:
        case KEY_VOLUMEDOWN:
            if (dn) { vol_dir = e.code == KEY_VOLUMEUP ? 1 : -1; vol_apply(vol_dir); vol_next = mono() + 0.45; }
            else vol_dir = 0;
            break;
        default: break;
        }
    }
    if (*fd >= 0 && r < 0 && errno != EAGAIN) {          /* casque deconnecte : le clavier virtuel disparait */
        L("%s : disparue", src);
        close(*fd);
        *fd = -1;
        seek_dir = 0;
        vol_dir = 0;
    }
}


/* ---------------------------------------------- pilotage par FIFO (tests) */
/* capture de l'image courante (copie RAM de l'ecran, remise a l'endroit) : BGRX 360x480, pour validation hors appareil */
static void snap(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) { L("snap: %s", strerror(errno)); return; }
    int fs = stride / 4;
    static uint32_t row[SW];
    for (int y = 0; y < SH; y++) {
        for (int x = 0; x < SW; x++) row[x] = ((uint32_t *)shadow)[(size_t)(SH - 1 - y) * fs + (SW - 1 - x)];
        fwrite(row, 4, SW, f);
    }
    fclose(f);
}
#define CTL_FIFO "/tmp/hibyui.ctl"
static int fd_ctl = -1;
static void ctl_init(void)
{
    unlink(CTL_FIFO);
    if (mkfifo(CTL_FIFO, 0600) == 0) fd_ctl = open(CTL_FIFO, O_RDWR | O_NONBLOCK);
}
static void ctl_log_status(void)
{
    astatus_t s;
    audio_get_status(&s);
    L("status: etat=%d piste=%d/%d pos=%u/%u ms att=%d (plafond %d) xruns=%u %u Hz %d bits \"%s\" | \"%s\"", s.state, s.qpos, s.qlen, s.pos_ms,
      s.dur_ms, s.att, s.att_cap, s.xruns, s.rate, s.bits, s.title, s.artist);
}
static void cache_flush(const char *why);
static void ctl_exec(char *line)
{
    lib_t *lib = ui_lib();
    char *arg = strchr(line, ' ');
    if (arg) *arg++ = 0;
    L("ctl: %s %s", line, arg ? arg : "");
    if (!strcmp(line, "toggle")) audio_toggle();
    else if (!strcmp(line, "pause")) audio_pause();
    else if (!strcmp(line, "resume")) audio_resume();
    else if (!strcmp(line, "stop")) audio_stop();
    else if (!strcmp(line, "next")) audio_next();
    else if (!strcmp(line, "prev")) audio_prev();
    else if (!strcmp(line, "seek") && arg) audio_seek_ms((uint32_t)atoi(arg));
    else if (!strcmp(line, "vol") && arg) { audio_vol_step(atoi(arg)); ui_vol_flash(); }
    else if (!strcmp(line, "status")) ctl_log_status();
    else if (!strcmp(line, "np")) ui_open_np();
    else if (!strcmp(line, "back")) ui_close_np();
    else if (!strcmp(line, "quit")) quit = 1;
    else if (!strcmp(line, "lang") && arg) app_set_lang(atoi(arg));
    else if (!strcmp(line, "shuffle") && arg) audio_set_shuffle(atoi(arg));
    else if (!strcmp(line, "repeat") && arg) audio_set_repeat(atoi(arg));
    else if (!strcmp(line, "settings")) ui_settings_open();
    else if (!strcmp(line, "rescan")) app_rescan();
    else if (!strcmp(line, "usb")) { bat_refresh(); usb_check(); }
    else if (!strcmp(line, "usbdac")) { if (usb_st == U_IDLE) usb_st = U_PROMPT; app_usb_choice(2); }
    else if (!strcmp(line, "dacquit")) app_dac_quit();
    else if (!strcmp(line, "usbstorage")) { if (usb_st == U_IDLE) usb_st = U_PROMPT; app_usb_choice(1); }
    else if (!strcmp(line, "sleepmin") && arg) app_set_sleep_min(atoi(arg));
    else if (!strcmp(line, "autooff") && arg) app_set_auto_off(atoi(arg));
    else if (!strcmp(line, "save")) persist(1);
    else if (!strcmp(line, "pwrdry")) { pwr_dry = 1; L("essai a blanc : arret, redemarrage et mise a jour non lances"); }
    else if (!strcmp(line, "blank") && arg) fb_blank(atoi(arg));
    else if (!strcmp(line, "tab") && arg) ui_set_tab(atoi(arg));
    else if (!strcmp(line, "theme") && arg) { ui_set_theme(atoi(arg)); persist(1); }
    else if (!strcmp(line, "gray") && arg) ui_set_gray(atoi(arg));
    else if (!strcmp(line, "page") && arg) ui_show_page(arg);
    else if (!strcmp(line, "search")) ui_search_set(arg ? arg : "");
    else if (!strcmp(line, "sfilter") && arg) ui_search_filter(atoi(arg));
    else if (!strcmp(line, "setrq") && arg) app_set_rq(atoi(arg));                  /* test : reglages « En ligne » */
    else if (!strcmp(line, "setbuf") && arg) app_set_nbuf(atoi(arg));
    else if (!strcmp(line, "setcov") && arg) app_set_covmax(atoi(arg));
    else if (!strcmp(line, "setdl") && arg) app_set_dldir(arg);
    else if (!strcmp(line, "jump") && arg) audio_jump(atoi(arg));
    else if (!strcmp(line, "radio") && arg) audio_play_station(radio_find(arg));
    else if (!strcmp(line, "timer") && arg) audio_set_timer(atoi(arg));
    else if (!strcmp(line, "snap")) snap(arg ? arg : "/tmp/snap.raw");
    else if (!strcmp(line, "tap") && arg) { int x = 0, y = 0; if (sscanf(arg, "%d %d", &x, &y) == 2) inject_start(x, y, x, y, 120); }
    else if (!strcmp(line, "drag") && arg) { int a, b, c, d, m = 300; if (sscanf(arg, "%d %d %d %d %d", &a, &b, &c, &d, &m) >= 4) inject_start(a, b, c, d, m); }
    else if (!strcmp(line, "screen") && arg) { if (!strcmp(arg, "off")) screen_set(0); else wake(); }
    else if (!strcmp(line, "wfadd") && arg) {                 /* test : "ssid|mot de passe" (sans mot de passe : reseau ouvert) */
        char *pw = strchr(arg, '|');
        if (pw) *pw++ = 0;
        L("ctl: wfadd -> %d", wifi_add(arg, pw));
    }
    else if (!strcmp(line, "wfforget") && arg) L("ctl: wfforget -> %d", wifi_forget(atoi(arg)));
    else if (!strcmp(line, "btroute")) { audio_set_bt(arg && strcmp(arg, "off") ? arg : NULL); L("ctl: btroute %s", arg ? arg : "off"); }   /* test : adresse, TEST (aplay -> DAC local) ou off */
    else if (!strcmp(line, "btpower") && arg) L("ctl: btpower -> %d", bt_power(atoi(arg)));
    else if (!strcmp(line, "btfake")) { char *nm = arg ? strchr(arg, '|') : NULL; if (nm) *nm++ = 0; bt_debug_fake(arg, nm); }
    else if (!strcmp(line, "sleepdry")) net_sleep_dry_run();
    else if (!strcmp(line, "dhcp")) wifi_dhcp_forget();
    else if (!strcmp(line, "powermenu")) { wake(); ui_power_menu(); }
    else if (!strcmp(line, "dropcache")) cache_flush("ctl");
    else if (!strcmp(line, "btscan")) L("ctl: btscan -> %d", bt_scan());
    else if (!strcmp(line, "btconn") && arg) L("ctl: btconn -> %d", bt_connect(arg, 0));
    else if (!strcmp(line, "btlow") && arg) { audio_set_bt_low(atoi(arg)); app_save_req(); }
    else if (!strcmp(line, "wg") && arg) { L("ctl: wg -> %d", wgapp_set(atoi(arg))); reach_reset(); app_save_req(); }
    else if (!strcmp(line, "btcaps") && arg) btcaps_fake(atoi(arg));                                       /* test : masque des codecs du casque factice */
    else if (!strcmp(line, "filter") && arg) { audio_set_filter(atoi(arg)); app_save_req(); }              /* essai : 0 net, 1 doux, 2 phase min. */
    else if (!strcmp(line, "btcodec") && arg) { audio_set_bt_codec(atoi(arg)); app_save_req(); }          /* test : 0 auto, 1 SBC, 2 AAC, 3 aptX, 4 LDAC */
    else if (!strcmp(line, "wfset") && arg) L("ctl: wfset -> %d", wifi_set(atoi(arg)));
    else if (!strcmp(line, "playall") && lib && lib->ntr) audio_play_queue(lib, lib->by_title, lib->ntr, arg ? atoi(arg) : 0);
    else if (!strcmp(line, "playrep") && arg && lib) {      /* playrep <fichier>|<n> : n copies de la piste (test long, gapless) */
        char *sp = strrchr(arg, '|');
        int n = sp ? atoi(sp + 1) : 2;
        if (sp) *sp = 0;
        if (n < 1) n = 1;
        if (n > 64) n = 64;
        for (int i = 0; i < lib->ntr; i++)
            if (!strcmp(LS(lib, lib->tr[i].path), arg)) {
                int q[64];
                for (int k = 0; k < n; k++) q[k] = i;
                audio_play_queue(lib, q, n, 0);
                return;
            }
        L("ctl: fichier inconnu %s", arg);
    } else if ((!strcmp(line, "playdir") || !strcmp(line, "playfile")) && arg && lib) {
        char *sp = strrchr(arg, '|');
        int start = 0;
        if (sp) { *sp = 0; start = atoi(sp + 1); }
        if (!strcmp(line, "playdir")) {
            for (int d = 1; d < lib->ndirs; d++)
                if (!strcmp(LS(lib, lib->dirs[d].path), arg) && lib->dv[d].nt) {
                    audio_play_queue(lib, lib->dv_trks + lib->dv[d].t0, lib->dv[d].nt, start);
                    return;
                }
            L("ctl: dossier inconnu %s", arg);
        } else {
            for (int i = 0; i < lib->ntr; i++)
                if (!strcmp(LS(lib, lib->tr[i].path), arg)) { audio_play_queue(lib, &i, 1, 0); return; }
            L("ctl: fichier inconnu %s", arg);
        }
    } else L("ctl: commande inconnue");
}
static void ctl_read(void)
{
    static char buf[1024];
    static int n;
    char tmp[256];
    ssize_t r = read(fd_ctl, tmp, sizeof tmp);
    for (ssize_t i = 0; i < r; i++) {
        if (tmp[i] == '\n') { buf[n] = 0; if (n) ctl_exec(buf); n = 0; }
        else if (n < (int)sizeof buf - 1) buf[n++] = tmp[i];
    }
}

/* ------------------------------------------------------------------- stats */
static long self_ticks(void)
{
    FILE *f = fopen("/proc/self/stat", "r");
    char buf[512];
    long u = 0, s = 0;
    if (!f) return 0;
    if (fgets(buf, sizeof buf, f)) {
        char *p = strrchr(buf, ')');
        if (p) sscanf(p + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %ld %ld", &u, &s);
    }
    fclose(f);
    return u + s;
}
static long kv_kb(const char *file, const char *key)
{
    FILE *f = fopen(file, "r");
    char line[128];
    long v = -1;
    size_t kl = strlen(key);
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) if (!strncmp(line, key, kl)) { v = atol(line + kl); break; }
    fclose(f);
    return v;
}
/* cache de pages : vide au repos quand la memoire libre est basse (le cache fait paraitre la memoire pleine) */
#define DROP_FREE_KB 8192
#define DROP_PERIOD_S 300.0
static void cache_flush(const char *why)
{
    mem_t a, b;
    sys_mem(&a);
    double t = mono();
    int r = sys_drop_caches();
    sys_mem(&b);
    L("cache (%s) : libre %ld -> %ld Ko, cache %ld -> %ld Ko, %.0f ms%s", why, a.free, b.free, a.cached, b.cached, (mono() - t) * 1e3, r ? " (echec)" : "");
}
static void sys_cpu(long *busy, long *total)
{
    FILE *f = fopen("/proc/stat", "r");
    long u = 0, n = 0, s = 0, i = 0, w = 0, q = 0, sq = 0;
    if (f) { if (fscanf(f, "cpu %ld %ld %ld %ld %ld %ld %ld", &u, &n, &s, &i, &w, &q, &sq) < 4) u = n = s = i = 0; fclose(f); }
    *total = u + n + s + i + w + q + sq;
    *busy = *total - i - w;
}

int main(int argc, char **argv)
{
    double t_main = mono();
    int opt;
    while ((opt = getopt(argc, argv, "r:b:C:s:T:t:R:Nf:l:S:XBP:A:L:")) != -1) {
        switch (opt) {
        case 'r': if (nroots < 8) roots[nroots++] = optarg; break;
        case 'b': opt_bl = atoi(optarg); opt_bl_set = 1; break;
        case 'C': opt_cap = atoi(optarg); break;
        case 's': opt_start = atoi(optarg); break;
        case 'T': opt_idle = atoi(optarg); break;
        case 't': opt_tmax = atoi(optarg); break;
        case 'R': opt_rt = atoi(optarg); break;
        case 'N': opt_scan = 0; break;
        case 'S': opt_sleep = atoi(optarg); break;
        case 'X': opt_norestore = 1; break;
        case 'B': opt_blank = 1; break;
        case 'A': opt_autoplay = atoi(optarg); break;
        case 'L': opt_splash = atof(optarg); break;     /* essai : montrer le logo de demarrage pendant N secondes */
        case 'P': opt_pldir = optarg; break;
        case 'f': opt_font = optarg; break;
        case 'l': opt_log = optarg; break;
        default: return 2;
        }
    }
    if (!nroots) roots[nroots++] = "/mnt/sd_0";
    for (int i = 0; i < nroots; i++) scan_roots[i] = roots[i];
    n_scan_roots = nroots;
    unlink(opt_log);
    lg = fopen(opt_log, "a");                   /* ajout : les ecritures repartent au debut apres troncature */
    if (!lg) { perror(opt_log); return 1; }
    setvbuf(lg, NULL, _IOLBF, 0);
    signal(SIGINT, onsig); signal(SIGTERM, onsig); signal(SIGHUP, onsig); signal(SIGPIPE, SIG_IGN);
    int relang = 0;                             /* relance apres un changement de langue (voir app_set_lang) */
    { const char *e = getenv("HIBYUI_RELANG"); if (e) { relang = atoi(e); unsetenv("HIBYUI_RELANG"); } }
    {
        double hold = relang ? 0 : opt_splash >= 0 ? opt_splash : since_boot() < SPLASH_UPTIME ? SPLASH_S : 0;
        if (hold > 0 && splash_show()) {
            last_pan = mono() + hold - PRESENT_GUARD_S;   /* present() attendra la fin avant d'envoyer la premiere vue */
            L("logo de demarrage : %.1f s", hold);
        }
    }
    mkdir(DATA_DIR, 0755);
    /* etat persistant : plafond, volume, veille (la ligne de commande a priorite pour -C / -S) */
    pstate_t ps;
    state_load(&ps);
    opt_lang = ps.valid && ps.lang >= 0 && ps.lang < LANG_N ? ps.lang : LANG_DEFAULT;
    i18n_set(opt_lang);                         /* avant tout texte : vues, messages, listes en ligne */
    lib_set_skip_the(ps.valid ? ps.skip_the : 0);
    if (ps.valid && ps.bl >= 1 && ps.bl <= 255 && !opt_bl_set) opt_bl = ps.bl;
    clk_init(ps.valid ? ps.tz : 0, ps.valid ? (time_t)ps.t_known : 0);
    net_set_auto_ntp(ps.valid ? ps.ntp_auto : 1);
    net_set_sleep_off(ps.valid ? ps.wf_slp : 0);
    bt_init();
    usb_gadget_init();
    if (ps.valid) { dsp_set_rg_mode(ps.rg_mode); dsp_set_eq(ps.eq_on, ps.eq_pre, ps.eq_c); dsp_magic_load(ps.eq_magic, ps.eqm_on, ps.eqm_pre); }
    rec_load();
    if (opt_cap < 0) opt_cap = ps.valid && ps.cap >= 0 ? ps.cap : DEFAULT_CAP;
    if (opt_cap > 255) opt_cap = 255;
    if (ps.valid && ps.att >= 0 && !opt_norestore) opt_start = ps.att;       /* volume memorise (jamais plus fort que le plafond) */
    if (opt_start > 255) opt_start = 255;
    if (opt_start < opt_cap) opt_start = opt_cap;
    sleep_min = opt_sleep >= 0 ? opt_sleep : ps.valid ? ps.sleep_min : 0;
    auto_off = ps.aoff < 0 ? 30 : ps.aoff;
    if (ps.aoff < 0 && opt_sleep < 0 && !sleep_min) {          /* premiere fois avec ce reglage : economies activees, modifiables ensuite */
        sleep_min = 5;
        net_set_sleep_off(1);
    }
    resume_boot = ps.valid ? ps.resume : 1;
    app_set_rq(ps.rq); app_set_nbuf(ps.nbuf); app_set_covmax(ps.covmax);
    app_set_dldir(ps.dldir);
    {
        saver_cfg_t *v = ui_saver_cfg();
        v->mode = ps.sv_mode > SV_OFF && ps.sv_mode < SV_N ? ps.sv_mode : SV_OFF;
        v->min = ps.sv_min >= 1 && ps.sv_min <= 60 ? ps.sv_min : 5;
        snprintf(v->file, sizeof v->file, "%s", ps.sv_file);
    }
    save_req = 0;                                  /* ces appels ne sont pas des changements de l'utilisateur */
    pst = ps;
    L(HIBYUI_NAME " %s, d'apres " HIBYUI_UPSTREAM " : plafond volume=%d (attenuation min), depart=%d, extinction=%d s, veille=%d min, rt=%d, etat %s", ui_version(), opt_cap, opt_start, opt_idle, sleep_min, opt_rt, ps.valid ? "restaure" : "absent");
    L("MemFree au demarrage : %ld Ko", kv_kb("/proc/meminfo", "MemFree:"));
    if (sd_present() && !sd_mounted()) sd_mount();

    /* framebuffer */
    fbfd = open("/dev/fb0", O_RDWR);
    if (fbfd < 0 || ioctl(fbfd, FBIOGET_VSCREENINFO, &vi) || ioctl(fbfd, FBIOGET_FSCREENINFO, &fi)) { L("fb0 : %s", strerror(errno)); return 1; }
    if (vi.bits_per_pixel != 32 || (int)vi.xres != SW || (int)vi.yres != SH) { L("format fb inattendu"); return 1; }
    stride = fi.line_length;
    fbmem = mmap(NULL, fi.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
    if (fbmem == MAP_FAILED) { L("mmap fb : %s", strerror(errno)); return 1; }
    shadow = calloc(1, (size_t)SH * stride);
    if (!shadow) { L("alloc shadow"); return 1; }
    memcpy(shadow, fbmem, (size_t)SH * stride);
    int bl_orig = bl_read();
    bl_write(opt_bl);
    L("retroeclairage : origine=%d -> %d", bl_orig, opt_bl);

    fd_touch = open("/dev/input/event2", O_RDONLY | O_NONBLOCK);
    fd_adc = open("/dev/input/event1", O_RDONLY | O_NONBLOCK);
    fd_gpio = open("/dev/input/event6", O_RDONLY | O_NONBLOCK);
    wire_switch(1);
    fd_wire = open("/dev/input/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    avrcp_scan();                                        /* casque deja connecte au lancement */

    /* bibliotheque (index precedent) puis analyse incrementale en arriere-plan */
    double t0 = mono();
    lib_t *lib = lib_load_index(INDEX_FILE);
    L("index : %s en %.0f ms (%d pistes)", lib ? "charge" : "absent", (mono() - t0) * 1e3, lib ? lib->ntr : 0);

    /* audio */
    if (audio_init(opt_start, opt_cap, opt_rt)) { L("audio_init a echoue"); bl_write(bl_orig); return 1; }
    audio_set_bt_low(ps.valid ? ps.bt_low : 0);
    wgapp_init(ps.valid ? ps.wg : 0);
    audio_set_bt_codec(ps.valid ? ps.btcodec : 0);
    audio_set_filter(ps.valid ? ps.dfilter : 1);
    audio_set_gain(ps.valid ? ps.gain : 0);

    /* LVGL */
    lv_init();
    lv_log_register_print_cb(log_cb);
    lv_tick_set_cb(tick_cb);
    lv_display_t *disp = lv_display_create(SW, SH);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
    uint32_t bufsz = lv_draw_buf_width_to_stride(SW, LV_COLOR_FORMAT_XRGB8888) * 60;
    uint8_t *b1 = aligned_alloc(64, (bufsz + 63) & ~63u), *b2 = aligned_alloc(64, (bufsz + 63) & ~63u);
    if (!b1 || !b2) { L("alloc tampons"); return 1; }
    lv_display_set_buffers(disp, b1, b2, bufsz, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_timer_set_period(lv_display_get_refr_timer(disp), 16);
    lv_indev_t *ptr = lv_indev_create();
    lv_indev_set_type(ptr, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(ptr, touch_read);
    lv_timer_set_period(lv_indev_get_read_timer(ptr), 16);

    /* msyh (latin, kana) d'abord ; default.otf (idéogrammes) en renfort, aussi pour les titres de musique dans toutes les langues.
     * En chinois et japonais c'est l'inverse, pour que kana et idéogrammes aient le meme dessin. Montserrat porte les symboles. */
    int cjk = opt_lang == LANG_ZH || opt_lang == LANG_JA;
    size_t n1 = 0, n2 = 0;
    const void *d1 = map_font(opt_font, &n1), *d2 = map_font(FONT_CJK, &n2);
    font_ko = map_font(FONT_KO, &font_ko_n);
    if (!font_ko) L("police %s absente : pas de hangul", FONT_KO);
    if (cjk && d2) { const void *d = d1; size_t n = n1; d1 = d2; n1 = n2; d2 = d; n2 = n; }
    lv_font_t *f13, *f16, *f20, *f24;
    if (!d1) {
        L("police %s illisible : repli Montserrat", opt_font);
        f13 = (lv_font_t *)&lv_font_montserrat_14; f16 = (lv_font_t *)&lv_font_montserrat_20; f20 = f16; f24 = (lv_font_t *)&lv_font_montserrat_28;
    } else {
        f13 = make_font(d1, n1, d2, n2, 13, 256, &lv_font_montserrat_14);
        f16 = make_font(d1, n1, d2, n2, 16, 256, &lv_font_montserrat_14);
        f20 = make_font(d1, n1, d2, n2, 20, 192, &lv_font_montserrat_20);
        f24 = make_font(d1, n1, d2, n2, 24, 128, &lv_font_montserrat_28);
        if (!f13 || !f16 || !f20 || !f24) { L("lv_tiny_ttf_create_data_ex a echoue"); return 1; }
    }

    radio_init();
    radio_hidden_set(ps.valid ? (unsigned)ps.rhide : 0);
    ui_init(f13, f16, f20, f24, lib, opt_scan, ps.valid ? ps.theme : HB_DEFAULT);
    fd_uev = sys_uevent_open();
    bat_refresh();
    if (ps.valid && !opt_norestore) {
        int restored = 0;
        ui_set_tab(ps.tab);
        audio_set_shuffle(ps.shuffle);
        audio_set_repeat(ps.repeat);
        if (ps.cur[0]) {
            int *qi = NULL, *qr = NULL, n = 0, done = 0, at = ps.qpos;
            uint32_t sig = 0;
            lib_t *q = qtext_load(DATA_DIR "/queue.tsv", lib, ps.cur, &at, &qi, &qr, &n);
            if (q) {
                audio_restore(q, qi, qr, n, at, ps.pos_ms);
                lib_unref(q);
                restored = 1;
                done = 1;
                L("restauration : file de %d pistes, piste %d, %u ms", n, at, ps.pos_ms);
            }
            free(qi); free(qr);
            qi = qr = NULL;
            n = done ? 0 : queue_load(&qi, &qr, &sig);         /* file au format d'avant */
            if (!done && lib && n > 0 && sig == lib_sig(lib) && ps.qpos >= 0 && ps.qpos < n && qi[ps.qpos] >= 0 && qi[ps.qpos] < lib->ntr &&
                !strcmp(LS(lib, lib->tr[qi[ps.qpos]].path), ps.cur)) {
                audio_restore(lib, qi, qr, n, ps.qpos, ps.pos_ms);
                restored = 1;
                L("restauration : file de %d pistes, piste %d, %u ms", n, ps.qpos, ps.pos_ms);
                done = 1;
            }
            if (!done && lib) {
                for (int i = 0; i < lib->ntr; i++)
                    if (!strcmp(LS(lib, lib->tr[i].path), ps.cur)) {
                        int r = 0;
                        audio_restore(lib, &i, &r, 1, 0, ps.pos_ms);
                        restored = 1;
                        L("restauration : piste seule %s (file perdue : index change)", ps.cur);
                        break;
                    }
            }
            free(qi); free(qr);
        }
        if (relang ? relang == 2 : resume_boot && opt_autoplay) {          /* derniere source : la radio notee, sinon le titre restaure */
            int r = radio_last_get();
            if (r >= 0) { L("reprise : radio %s", radio_station(r)->id); audio_play_station(r); }
            else if (restored) { L("reprise : musique locale"); audio_resume(); }
        }
    }
    last_wake = mono();
    if (opt_scan) scan_start(roots, nroots, lib);
    last_act = mono();
    ctl_init();

    struct pollfd pf[12];
    int np = 0;
    int idx_touch = -1, idx_adc = -1, idx_gpio = -1, idx_au = np, idx_cv, idx_sc;
    pf[np++] = (struct pollfd){audio_event_fd(), POLLIN, 0};
    idx_cv = np; pf[np++] = (struct pollfd){cover_event_fd(), POLLIN, 0};          /* -1 tant que non demarre : ignore */
    idx_sc = np; pf[np++] = (struct pollfd){scan_event_fd(), POLLIN, 0};
    int idx_uev = np;
    pf[np++] = (struct pollfd){fd_uev, POLLIN, 0};
    int idx_ctl = np;
    pf[np++] = (struct pollfd){fd_ctl, POLLIN, 0};
    int idx_bt = np;
    pf[np++] = (struct pollfd){bt_event_fd(), POLLIN, 0};
    if (fd_touch >= 0) { idx_touch = np; pf[np++] = (struct pollfd){fd_touch, POLLIN, 0}; }
    if (fd_adc >= 0) { idx_adc = np; pf[np++] = (struct pollfd){fd_adc, POLLIN, 0}; }
    if (fd_gpio >= 0) { idx_gpio = np; pf[np++] = (struct pollfd){fd_gpio, POLLIN, 0}; }
    pf[np++] = (struct pollfd){fd_wire, POLLIN, 0};
    int idx_avrcp = np;
    pf[np++] = (struct pollfd){fd_avrcp, POLLIN, 0};

    double t_loop = mono(), t_stat = t_loop;
    long tk0 = self_ticks(), sb0, st0;
    sys_cpu(&sb0, &st0);
    int first = 1;
    L("demarrage : main -> boucle = %.0f ms", (t_loop - t_main) * 1e3);

    hang_init(opt_log);
    pl_start(relang);
    double idle_since = boottime();
    int rtc_ko = 0, wake_todo = 0;        /* wake_todo : reveil par l'alarme, reseau et Bluetooth pas encore rallumes */
    while (!quit) {
        double now = mono();
        hang_ui();
        if (opt_tmax && now - t_loop > opt_tmax) break;
        int timeout = 1000;
        if (screen_on) {
            uint32_t d = lv_timer_handler();
            if (first) { first = 0; L("premiere image : %.0f ms apres le lancement ; MemFree=%ld Ko RSS=%ld Ko", (mono() - t_main) * 1e3, kv_kb("/proc/meminfo", "MemFree:"), kv_kb("/proc/self/status", "VmRSS:")); }
            timeout = d > 50 ? 50 : d < 1 ? 1 : (int)d;
        }
        if (vol_dir) { double dt = vol_next - mono(); if (dt < 0) dt = 0; if ((int)(dt * 1000) + 1 < timeout) timeout = (int)(dt * 1000) + 1; }
        if (power_down) timeout = timeout < 100 ? timeout : 100;
        { double pw = present_wait(); if (pw >= 0 && (int)(pw * 1000) + 1 < timeout) timeout = (int)(pw * 1000) + 1; }
        if (pf[idx_cv].fd < 0) pf[idx_cv].fd = cover_event_fd();
        pf[idx_bt].fd = bt_event_fd();
        pf[idx_avrcp].fd = fd_avrcp;
        if (seek_dir && timeout > 100) timeout = 100;
        if (avrcp_tries && timeout > 500) timeout = 500;
        if (bl_wait && timeout > 10) timeout = 10;
        poll(pf, np, timeout);
        present();
        if (bl_wait && n_present > bl_wait_pres && mono() - last_pan >= 0.035) { bl_write(opt_bl); bl_wait = 0; panel_stale = 0; }
        touch_drain();
        inject_step();
        keys_drain(fd_adc);
        keys_drain(fd_gpio);
        remote_drain(&fd_wire, "telecommande filaire");
        remote_drain(&fd_avrcp, "telecommande Bluetooth");
        if (avrcp_tries && mono() >= avrcp_next) {       /* mdev cree le noeud un peu apres l'annonce du noyau */
            avrcp_scan();
            avrcp_tries = fd_avrcp >= 0 ? 0 : avrcp_tries - 1;
            avrcp_next = mono() + 0.5;
        }
        if (seek_dir && mono() >= seek_next) {
            if (mono() >= seek_end) seek_dir = 0;
            else { remote_seek(seek_dir); seek_next = mono() + 0.6; }
        }
        if (pf[idx_au].revents & POLLIN) { ui_audio_event(); save_req = 1; pl_note(); }
        if (pf[idx_cv].fd >= 0 && (pf[idx_cv].revents & POLLIN)) ui_cover_event();
        if (pf[idx_sc].revents & POLLIN) {
            lib_t *n = scan_take_result();
            if (n) { L("bibliotheque mise a jour : %d pistes", n->ntr); ui_set_lib(n); }
            ui_scan_tick();
        }
        if (fd_uev >= 0 && (pf[idx_uev].revents & POLLIN)) {
            unsigned ev = sys_uevent_read(fd_uev);
            if (ev & EVT_INPUT) { avrcp_tries = 6; avrcp_next = mono() + 0.3; }
            if (ev & EVT_POWER) { bat_refresh(); pwrlog_tick(time(NULL), mono(), pl_now()); if (ev & EVT_USB) usb_check(); else if (usb_st == U_STORAGE || usb_st == U_PROMPT || usb_st == U_DAC) usb_check(); }
            if (ev & (EVT_SD_ADD | EVT_SD_REMOVE)) sd_event(ev);
        }
        if (pf[idx_ctl].revents & POLLIN) ctl_read();
        if (net_tick(screen_on)) ui_net_event();
        if (screen_on) net_wake_restore();             /* veille abandonnee apres la coupure : on rallume */
        if (bt_tick()) ui_bt_event();
        (void)idx_touch; (void)idx_adc; (void)idx_gpio;
        now = mono();
        if (vol_dir && now >= vol_next) { vol_apply(vol_dir); vol_next = now + 0.12; }
        if (power_down && now - power_t >= 1.0) { power_down = 0; L("Power long : menu"); wake(); ui_power_menu(); }
        if (screen_on && !ui_saver_on()) lock_on = 0;
        if (screen_on && opt_idle > 0 && now - last_act > opt_idle) {
            if (ui_saver_on()) { if (lock_on || now - last_act > opt_idle + ui_saver_cfg()->min * 60) screen_set(0); }
            else { if (usb_st != U_IDLE || !ui_saver_start()) screen_set(0); }
        }
        {
            astatus_t s;
            audio_get_status(&s);
            /* derniere source (le mode stockage USB coupe la radio sans la faire oublier) et titres entendus */
            static int seen_radio;
            static char seen_title[sizeof s.path];
            if (s.radio != seen_radio && !s.locked) {
                radio_last_set(s.radio - 1);
                const station_t *x = radio_station(s.radio - 1);
                if (x && !strncmp(x->id, "rb-", 3)) rb_click(x->id + 3);      /* l'annuaire compte les ecoutes */
                seen_radio = s.radio;
            }
            if (s.radio && s.rsong && strcmp(s.path, seen_title)) {
                snprintf(seen_title, sizeof seen_title, "%s", s.path);
                radio_hist_add(s.radio - 1, s.rsong == 1 ? s.artist : "", s.title);
            }
            nv_play_tick(s.path, s.state == AS_PLAYING && !s.radio, s.pos_ms, s.dur_ms);     /* ecoutes remontees a Navidrome */
            if (ui_get_tab() != pst.tab) save_req = 1;
            if ((save_req && now - last_save >= 1.0) || (s.state == AS_PLAYING && now - last_save >= 10.0)) persist(0);
            static double t_bat;
            if (now - t_bat >= (bat.mv > 2500 && bat.mv < LOW_MV + 100 ? 10.0 : 30.0)) {
                t_bat = now; bat_refresh(); usb_check();
                pwrlog_tick(time(NULL), mono(), pl_now());
                low_battery();
                static double t_drop = -DROP_PERIOD_S;
                mem_t m;
                sys_mem(&m);
                if (!screen_on && s.state != AS_PLAYING && !scan_busy() && usb_st == U_IDLE && m.free < DROP_FREE_KB && now - t_drop >= DROP_PERIOD_S) {
                    t_drop = now;
                    cache_flush("repos");
                }
            }
            /* extinction automatique : rien ne se passe depuis auto_off minutes, veille comprise */
            dlstat_t dl;
            dl_status(&dl);
            if (screen_on || s.state == AS_PLAYING || bat.usb_online || bat.ac_online || usb_st != U_IDLE || scan_busy() || s.locked || dl.active || power_down) idle_since = boottime();
            double off_in = auto_off > 0 ? auto_off * 60.0 - (boottime() - idle_since) : 1e9;
            if (off_in <= 0 && now - last_wake >= 3.0 && !quit) power_off_self("auto_off", "idle_timer");      /* 3 s : le bouton qui a pu reveiller passe d'abord */
            if (wake_todo && !quit && (screen_on || off_in > 5)) { wake_todo = 0; net_wake_restore(); bt_wake(); }      /* finalement on ne s'eteint pas */
            /* veille profonde : ecran eteint, rien ne joue, pas de cable, pas d'analyse */
            if (sleep_min > 0 && !quit && !(auto_off > 0 && (rtc_ko || off_in < 60)) && !screen_on && usb_st == U_IDLE && s.state != AS_PLAYING && !bat.usb_online && !bat.ac_online &&
                !scan_busy() && !s.locked && now - screen_off_t >= sleep_min * 60.0 && now - last_wake >= 20.0 && !power_down && bt_sleep_ready() && net_sleep_ready()) {
                double dur = 0;
                L("veille : echo mem (batterie %d%%)", bat.cap);
                int alarm = auto_off > 0 ? (int)off_in + 1 : 0;
                if (alarm && sys_rtc_alarm(alarm)) {       /* sans reveil, l'extinction n'aurait jamais lieu : on reste en attente, ecran eteint */
                    rtc_ko = 1;
                    L("veille : alarme du RTC refusee (%s), attente de l'extinction automatique", strerror(errno));
                    net_wake_restore(); bt_wake();
                    continue;
                }
                persist(1);
                pwrlog_sleep(time(NULL), mono(), pl_now(), alarm);
                fb_blank(1);
                int r = sys_suspend(&dur);
                if (alarm) sys_rtc_alarm(0);
                int by_rtc = alarm && !r && dur >= alarm - 2 && dur <= alarm + 30;
                wake_todo = by_rtc;
                if (!by_rtc) { net_wake_restore(); bt_wake(); }
                last_wake = mono();
                panel_stale = 1;
                if (!opt_blank) fb_blank(0);
                bat_refresh();
                if (alarm && !r && dur > alarm + 30) rtc_ko = 1;          /* alarme acceptee mais sans effet */
                pwrlog_wake(time(NULL), mono(), pl_now(), dur, !r, r ? "none" : by_rtc ? "rtc_alarm" : bat.usb_online || bat.ac_online ? "usb_power" : rtc_ko ? "button(rtc_alarm_missed)" : "button_or_other");
                L("veille : reveil apres %.1f s (r=%d, %s) batterie %d%%", dur, r, r ? strerror(errno) : "ok", bat.cap);
                usb_check();
            }
        }
        if (now - t_stat >= 10.0) {
            long tk1 = self_ticks(), sb1, st1;
            sys_cpu(&sb1, &st1);
            astatus_t s;
            audio_get_status(&s);
            L("stat : cpu process=%.1f%% systeme=%.1f%% | RSS=%ld Ko MemFree=%ld Ko | audio %s piste %d/%d pos %u/%u ms xruns=%u | ecran %s",
              (tk1 - tk0) * 10.0 / 1000.0 / (now - t_stat) * 100.0, st1 > st0 ? 100.0 * (sb1 - sb0) / (st1 - st0) : 0.0,
              kv_kb("/proc/self/status", "VmRSS:"), kv_kb("/proc/meminfo", "MemFree:"),
              s.state == AS_PLAYING ? "lecture" : s.state == AS_PAUSED ? "pause" : "arret", s.qpos, s.qlen, s.pos_ms, s.dur_ms, s.xruns,
              screen_on ? "on" : "off");
            L("affichage : %u pans depuis le lancement", n_present);
            sys_battery(&bat);
            L("batterie : %d%% (noyau %d%%) %d mV axp=%d mA etat=%s usb=%d ac=%d usb_state=%s", bat.cap, bat.raw, bat.mv, bat.ma, bat.status, bat.usb_online, bat.ac_online, bat.usb_state);
            tk0 = tk1; sb0 = sb1; st0 = st1; t_stat = now;
            ui_scan_tick();
        }
    }

    static const char *const why[] = {"", " : extinction", " : redemarrage", " : mise a jour du firmware", " : retour a HiBy"};
    L("arret demande%s", why[pwr_req]);
    persist(1);
    if (usb_st == U_STORAGE) { usb_storage_off(); sd_mount(); }
    if (usb_st == U_DAC) dac_stop();
    pl_stop();
    audio_shutdown();
    unlink(CTL_FIFO);
    net_wake_restore();
    wire_switch(0);                             /* comme au demarrage */
    present();                                  /* derniere image en attente (garde respectee) */
    memset(shadow, 0, (size_t)SH * stride);
    dx1 = 0; dx2 = SW - 1; dy1 = 0; dy2 = SH - 1; dirty = 1;
    { double w = present_wait(); if (w > 0) usleep((useconds_t)(w * 1e6) + 500); }
    present();
    usleep(40000);                              /* laisse finir le transfert avant de couper */
    if (relaunch && !pwr_req) {                 /* meme processus, meme ligne de commande : le script de lancement ne voit rien */
        L("relance de l'interface");
        fclose(lg);
        for (int fd = 3; fd < 1024; fd++) close(fd);
        setenv("HIBYUI_RELANG", relaunch == 2 ? "2" : "1", 1);
        char self[256];                         /* le vrai chemin : le processus garde son nom (killall, journaux) */
        ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
        if (k > 0) { self[k] = 0; execv(self, argv); }
        execv("/proc/self/exe", argv);          /* fichier remplace entre-temps */
        return 1;                               /* sortie anormale : le script de lancement redemarre l'interface */
    }
    if (pwr_req == PW_UPDATE) {                 /* le noyau redemarre sans passer par init : liberer la carte ici */
        scan_abort();
        for (int k = 0; k < 300 && scan_busy(); k++) usleep(10000);
        cover_quiesce(1);
        if (sd_mounted() && sd_umount(0)) { L("carte occupee : demontage differe"); sd_umount(1); }
    }
    if (pwr_req && pwr_dry) L("essai a blanc : aucune commande lancee");
    else if (pwr_req) {                         /* ecran laisse eteint ; init fait le reste (rcK, demontage des disques) */
        const char *cmd = pwr_req == PW_OFF ? "/sbin/poweroff" : "/sbin/reboot";
        bl_write(0);
        sync();
        if (pwr_req == PW_UPDATE) {             /* comme le menu HiBy : le recovery lit r3.upt sur la carte */
            L("echo recovery > /proc/jz/reset/reset");
            fflush(lg);
            int fd = open("/proc/jz/reset/reset", O_WRONLY);
            if (fd < 0 || write(fd, "recovery\n", 9) != 9) L("recovery : %s", strerror(errno));
            if (fd >= 0) close(fd);
            sleep(5);                           /* toujours la : redemarrage ordinaire */
        }
        L("%s", cmd);
        fflush(lg);
        execl(cmd, cmd, (char *)NULL);
        L("%s : %s", cmd, strerror(errno));
    }
    if (bl_orig >= 0) bl_write(bl_orig);
    L("retroeclairage restaure a %d, fin", bl_orig);
    fclose(lg);
    return pwr_req != 0;                        /* 1 : la commande d'arret n'a pas pu etre lancee */
}
