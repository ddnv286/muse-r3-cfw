/*
 * M.U.S.E. (derived from Tierce CF): music player for HiBy R3 (X1000). Static binary, started at boot by /ui_data/player (or by hand).
 * Writes: /data/hibyui (index, covers), /tmp (log), backlight sysfs; never /dev/mtd*, never /ui_data.
 *
 *   hibyui [-r root]... [-b level] [-C cap] [-s start] [-T sec] [-t sec] [-R 0|1] [-N] [-f font] [-l log]
 *     -r  music folder (repeatable, default /mnt/sd_0)       -b  backlight 0..255 (default 128)
 *     -C  volume cap (smallest attenuation, default 90)      -s  starting attenuation (default 160; 255 = silence)
 *     -T  screen off after N s without activity (default 30) -t  automatic stop after N s (default: never)
 *     -R  real time priority of the audio thread (default 1) -N  do not scan the library
 * Buttons: Play = play/pause, Next/Prev = next/previous track, Vol+/- = volume (they work with the screen off).
 * Power: short press = screen on/off; long press (>= 1 s) = quit. Quitting puts the hardware volume back to 255.
 * Log: /tmp/hibyui.log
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
#include "btbus.h"
#include "btdiag.h"
#include "slpgate.h"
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
#include "usbchg.h"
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
static int relaunch;                       /* language change: 1 restart paused, 2 restart and resume playback */
static int pwr_req;                       /* PW_* requested by a menu; 0 = signal / end of test */
static int pwr_dry;                       /* trial: logs the final command without running it */
#define LOG_MAX (512 * 1024)              /* the log is in RAM (/tmp): beyond this it starts again from zero */
void L(const char *f, ...)
{
    if (btdiag_wants(f)) {                /* also kept for the card, see btdiag.h */
        char b[400];
        va_list v;
        va_start(v, f);
        vsnprintf(b, sizeof b, f, v);
        va_end(v);
        btdiag_add(b);
    }
    if (!lg) return;
    struct stat st;
    if (!fstat(fileno(lg), &st) && st.st_size > LOG_MAX && ftruncate(fileno(lg), 0)) { /* harmless */ }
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
/* tiny_ttf reports "cache not allocated" for each glyph missing from the font (Play/Pause symbols U+F04B/C
   drawn by the fallback font): harmless, kept out of the log. */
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
static const void *font_ko;               /* Korean.ttf from HiBy: the other two fonts have no hangul */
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
static int opt_autoplay = 1;              /* -A 0: never start playing automatically (tests) */
static double opt_splash = -1;            /* -L: forced duration of the startup logo (tests) */
static int resume_boot = 1;               /* "Resume at startup" setting */
#define DEFAULT_CAP 90
#define FONT_CJK "/usr/resource/fonts/default.otf"
#define FONT_KO  "/usr/resource/fonts/Korean.ttf"
static const char *opt_font = "/usr/resource/fonts/msyh.ttf", *opt_log = "/tmp/hibyui.log";
static const char *roots[8];
static int nroots;

/* ----------------------------------------------------------- backlight */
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
static int panel_stale;                  /* after sleep / blank: the panel shows noise until a picture has been transferred */
static int bl_wait;                      /* backlight delayed until the 1st picture after waking */
static unsigned bl_wait_pres;
extern unsigned n_present_g;
static void fb_blank(int on);
static double last_wake;
static void pl_note(void);
static void saver_off(void);
static double last_act;
static int lock_on;                      /* screensaver shown by Power: the screen goes off after the usual inactivity */
static void screen_set(int on)
{
    if (on == screen_on) return;
    screen_on = on;
    if (on && fb_blanked) { fb_blank(0); panel_stale = 1; }   /* LCD controller first, then backlight */
    if (on && panel_stale) { bl_wait = 1; bl_wait_pres = n_present_g; }   /* [V] visible noise when turned on before the 1st picture */
    else bl_write(on ? opt_bl : 0);
    if (!on) { bl_wait = 0; ui_power_close(); saver_off(); }      /* no power menu left under the finger when waking */
    if (!on && opt_blank) fb_blank(1);
    if (on) ui_wake();
    pl_note();
    L("ecran %s", on ? "allume" : "eteint");
}
/* Screen off: only a short press on Power turns it back on (wake). Touch, other buttons and
 * events do not; activity() only postpones the automatic power off. */
static void activity(void)
{
    if (screen_on) last_act = mono();
}
static void wake(void)
{
    last_act = mono();
    ui_saver_stop();                 /* what turns the screen on (USB prompt, power menu) must be seen */
    screen_set(1);
}

/* -------------------------------------------------------------- framebuffer */
static int fbfd, stride;
static void fb_blank(int on)         /* FBIOBLANK: turns the LCD controller off (power saving trial) */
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
/* M.U.S.E. startup screen (splash.h: palette of 256 colours on a plain background). The HiBy logo of the power-on stays in place: it is only replaced on the screen, here, when
 * this interface starts (the original interface never comes through here). Same 180 deg rotation as flush_cb. */
#define SPLASH_S      2.0           /* minimum time on the screen */
#define SPLASH_UPTIME 60            /* beyond this, it is a relaunch and not a startup */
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
            usleep(40000);                            /* the panel sometimes misses a transfer (§67): it is sent again */
            ioctl(fd, FBIOPAN_DISPLAY, &v);
            munmap(m, f.smem_len);
        }
    }
    close(fd);
    return ok;
}
/* seconds since the kernel started */
static double since_boot(void)
{
    double up = 1e9;
    FILE *p = fopen("/proc/uptime", "r");
    if (p) { if (fscanf(p, "%lf", &up) != 1) up = 1e9; fclose(p); }
    return up;
}
/* Display without tearing.
 * [V §17] The panel is an SLCD driven by TE: an FBIOPAN_DISPLAY arms a transfer that starts at the
 * next TE edge and reads the fb for ~8 ms (end 9.9-23.9 ms after the pan). Double buffering through
 * yoffset=480 is ignored by the driver (yres_virtual stays 480, page 1 never shown). So:
 *  - LVGL draws into a copy in RAM (shadow, same coordinates as the fb: 180 deg rotation already done);
 *  - present() copies the changed rectangle to the fb then does ONE pan, and only if the previous transfer
 *    is over (guard PRESENT_GUARD_S after the last pan): the fb is never written during a transfer.
 * [V §67] Still, the panel sometimes keeps a third of the previous view while the fb is right (unknown cause,
 * downstream of the memory), and a resend soon after fails too. So a large change is sent again, without copying,
 * at the delays REPAN_S counted from the last picture. */
#define PRESENT_GUARD_S 0.026
static const double REPAN_S[] = {0.080, 0.300, 0.900};
#define REPAN_N ((int)(sizeof REPAN_S / sizeof REPAN_S[0]))
static uint8_t *shadow;
static int dx1, dy1, dx2, dy2, dirty;           /* dirty rectangle in fb coordinates (inclusive) */
static double last_pan, repan_at, repan_base; /* repan_at: next resend of the same picture (0 = none) */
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
/* seconds before present() can act (0 = now, <0 = nothing to do) */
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
    if (!dirty) {                                /* resend: the fb did not change */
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
    if (big || repan_at) { repan_k = 0; repan_base = last_pan; repan_at = repan_base + REPAN_S[0]; }   /* a small change that follows postpones the resends */
    n_present++;
    n_present_g = n_present;
}


/* ------------------------------------------------------- system state (USB, SD, battery, sleep, persistence) */
enum { U_IDLE, U_PROMPT, U_STORAGE, U_DAC };
static int usb_st, usb_dismissed;
/* charge-only mode, like the original firmware: started by the cable, nothing but the charging screen.
 * Holding Power starts the player (relaunch), pulling the cable out powers off. Turning off with the cable in comes here too. */
static int chg_mode, chg_exit;
static int chg_off;                      /* charge mode entered by turning off with the cable in: 1 from the menu, 2 by itself (screen left off) */
static int light0 = -1;                  /* pattern of the light before charge mode */
static int bat_st;                       /* BG_* */
static double usb_gone;                  /* cable gone since (mono), 0: there */
static batleft_t bleft;                  /* mean current on battery: remaining time */
static bat_t bat;
static int fd_uev = -1;
static int sleep_min;                       /* deep sleep (minutes, 0 = never) */
static pstate_t pst;                        /* last state written / restored */
static unsigned saved_qrev = (unsigned)-1;
static double last_save;
static int save_req;
static int opt_rq, opt_nbuf = 4, opt_covmax = 5;       /* "Online" settings */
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
/* charge mode only: the rest of the time the light is left as it is */
static void chg_light(void)
{
    static int light = -1;
    int p = usbchg_light(bat_st, light);
    if (p == light) return;
    light = p;
    int r = sys_light_set(p);
    L("voyant : motif %d -> %d (%s)", p, r, bat.status);
    pwrlog_note(time(NULL), "CHARGE_LIGHT", "%s pct=%d status=%s result=%s", p == LIGHT_RED ? "red" : p == LIGHT_GREEN ? "green" : "off", bat.cap, bat.status, r ? "error" : "ok");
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
    int st = batgauge_state(boottime(), bat.mv, bat.chip, cable, bat.status);
    bat_st = st;
    if (cable) snprintf(bat.status, sizeof bat.status, "%s", st == BG_FULL ? "Full" : st == BG_CHARGING ? "Charging" : "Not charging");
    int p = batgauge_update(boottime(), bat.mv, st, screen_on);
    batleft_feed(&bleft, boottime(), bat.ma, cable);
    bat.left_min = -1;
    if (p >= 0) {
        bat.cap = p;
        bat.valid = 1;
        if (!cable) bat.left_min = batleft_min(&bleft, p);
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
    if (chg_mode) chg_light();
}

/* ------------------------------------------------------------ power log (pwrlog.h) and automatic power off */
#define DIAG_DIR "/mnt/sd_0/R3_RESCUE/Diagnostics"
#define LOW_MV 3350                  /* shutdown voltage: under load, a Li-ion battery then has only 2 to 3 % left */
static int auto_off;                 /* minutes, 0 = never */
static const char *pwr_why, *pwr_from;      /* origin of a shutdown decided here (otherwise: menu) */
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
    if (t - t0 >= 1000) { cpu = t0 ? (int)(100 * (b - b0) / (t - t0)) : 0; b0 = b; t0 = t; }      /* 10 s at least */
    const char *e = strrchr(s.path, '.');
    if (s.radio) snprintf(fmt, sizeof fmt, "radio");
    else snprintf(fmt, sizeof fmt, "%.5s-%u-%d", e && !strpbrk(e, "/,\"") ? e + 1 : "?", s.rate, s.bits);
    p = (pl_sample_t){.pct = bat.valid ? bat.cap : -1, .raw = bat.raw, .mv = bat.mv, .ma = bat.ma, .axp = bat.axp, .plugged = bat.usb_online || bat.ac_online,
                      .screen = screen_on, .bl = opt_bl, .play = s.state == AS_PLAYING ? 2 : s.state == AS_PAUSED ? 1 : 0,
                      .wifi = net_wifi()->state != WF_OFF, .bt = bt_status()->state == BTS_ON, .cpu = cpu, .status = bat.status, .fmt = fmt,
                      .out = s.bt ? "bluetooth" : s.outm == AOUT_LINE ? "line" : s.outm == AOUT_COAX ? "coax" : "phones"};
    return &p;
}
/* Bluetooth log: every 10 s while a headset is the output */
static void bt_diag(double now)
{
    static double t, t_fl;
    static bthci_t h0;
    static char said[300];
    astatus_t s;
    audio_get_status(&s);
    const char *mac = bt_status()->cur_mac;
    if (s.bt && mac[0] && now - t >= 10) {
        t = now;
        int alive, att, cap, peak, act = 0;
        unsigned fr, mask = 0;
        bthci_t h = {0};
        char st[16], e[300] = "";
        audio_bt_diag(&alive, &att, &cap, &fr, &peak);
        int hr = btdiag_hci(&h);
        btbus_sink_text(mac, st, sizeof st);
        btcaps_get(mac, &mask, &act);
        char b[400];
        snprintf(b, sizeof b, "player=%s aplay=%d att=%d cap=%d gain=%d rg=%.1fdB frames=%u peak=%ddB stream=%s codec=%d/%d hci=%s acl_tx=%u acl_rx=%u sco_tx=%u err_tx=%u bytes_tx=%u",
                 s.state == AS_PLAYING ? "playing" : s.state == AS_PAUSED ? "paused" : "idle", alive, att, cap, audio_get_gain(), s.rg_db, fr, btdiag_db(peak), st, audio_get_bt_codec(), act,
                 hr ? "?" : "ok", h.acl_tx - h0.acl_tx, h.acl_rx - h0.acl_rx, h.sco_tx - h0.sco_tx, h.err_tx - h0.err_tx, h.byte_tx - h0.byte_tx);
        h0 = h;
        btdiag_add(b);
        FILE *f = fopen("/tmp/hibyui_aplay.log", "re");           /* aplay may complain without stopping */
        if (f) { size_t n = fread(e, 1, sizeof e - 1, f); e[n] = 0; fclose(f); }
        if (strcmp(e, said)) { snprintf(said, sizeof said, "%s", e); if (e[0]) { snprintf(b, sizeof b, "aplay: %s", e); btdiag_add(b); } }
    }
    if (now - t_fl >= 5) { t_fl = now; btdiag_flush(DIAG_DIR, time(NULL)); }
}
static void pl_note(void) { pwrlog_state(mono(), pl_now()); }
static void boot_id(char *id)          /* 48 bytes */
{
    snprintf(id, 48, "?");
    int fd = open("/proc/sys/kernel/random/boot_id", O_RDONLY | O_CLOEXEC);
    ssize_t r = fd >= 0 ? read(fd, id, 36) : -1;
    if (fd >= 0) close(fd);
    if (r == 36) id[36] = 0;
}
static void pl_start(int relang, int from_chg)
{
    char id[48];
    boot_id(id);
    pl_open_t o = {.data_dir = DATA_DIR, .diag_dir = DIAG_DIR, .boot_log = DIAG_DIR "/boot.log", .boot_id = id, .version = HIBYUI_BUILD_NO "-" HIBYUI_BUILD,
                   .src = sys_poweron_src(), .relaunch = relang != 0 || from_chg || chg_off, .uptime = boottime(),
                   .relaunch_by = from_chg ? "charge_mode_exit" : chg_off ? "off_while_plugged" : NULL};
    pwrlog_open(&o, time(NULL), mono(), pl_now());
}
static void pl_stop(void)
{
    const char *why = relaunch && !pwr_req ? "ui_restart" : "stopped_by_system", *from = relaunch && !pwr_req ? chg_exit ? "charge_mode_exit" : "language_setting" : "signal";
    if (pwr_why) { why = pwr_why; from = pwr_from; }
    else if (pwr_req == PW_OFF) { why = "user_power_off"; from = "power_menu"; }
    else if (pwr_req == PW_REBOOT) { why = "reboot"; from = "power_menu"; }
    else if (pwr_req == PW_UPDATE) { why = "firmware_update"; from = "settings"; }
    else if (pwr_req == PW_HIBY) { why = "switch_to_hiby"; from = "settings"; }
    pwrlog_exit(time(NULL), mono(), pl_now(), why, from);
    btdiag_flush(DIAG_DIR, time(NULL));
}
static void power_off_self(const char *why, const char *from)
{
    L("arret automatique : %s (%s), batterie %d%% %d mV", why, from, bat.cap, bat.mv);
    pwr_why = why; pwr_from = from;
    app_power(PW_OFF);
}
/* battery almost empty: warn, then shut down cleanly. The gauge alone is not enough (it may wrongly say 0 %): the voltage decides */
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
    if (chg_mode) return;                    /* nothing restored in charge mode: the saved queue and position stay as they are */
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
    if (s.path[0] && n > 0 && !s.radio) {          /* on radio, the place in the local queue is kept */
        p.qpos = s.qpos; p.pos_ms = s.pos_ms;
        snprintf(p.cur, sizeof p.cur, "%s", s.path);
    }
    p.att = s.bt ? s.att_alt : s.att; p.att_bt = s.bt ? s.att : s.att_alt; p.cap = s.att_cap; p.shuffle = s.shuffle; p.repeat = s.repeat; p.tab = ui_get_tab(); p.sleep_min = sleep_min; p.theme = ui_get_theme(); p.skip_the = lib_get_skip_the();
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
/* "Online" settings */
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
    dl_get_dir(opt_dldir, sizeof opt_dldir);          /* the cleaned name, as it will be used */
    save_req = 1;
    L("reglage : dossier de telechargement Jamendo = %s", opt_dldir);
}
long app_cover_bytes(void) { return dir_bytes(COVER_DIR); }          /* what the "Cover cache" setting limits */
long app_cache_bytes(void) { return dir_bytes(COVER_DIR) + dir_bytes(THUMB_DIR) + dir_bytes(DATA_DIR "/radio"); }
void app_cache_clear(void)
{
    cover_clear();
    radio_logo_clear();
    jm_img_clear();
    L("cache d'images vide");
}
/* language: the views are built with their texts, so the state is saved and the program relaunches itself */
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
    if (mode == PW_HIBY) {                      /* the startup script consumes this file: valid once */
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

void app_rescan_quiet(void)                  /* after a download: without a message */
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
    dl_stop_wait();                          /* no file open on the card any more */
    scan_abort();
    for (int i = 0; i < 300 && scan_busy(); i++) usleep(10000);
    cover_quiesce(1);
    if (sd_umount(0) || usb_storage_on()) {
        L("USB : echec du mode stockage (%s)", strerror(errno));
        pwrlog_note(time(NULL), "USB_STORAGE", "result=failed error=%s", strerror(errno));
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
    pwrlog_note(time(NULL), "USB_STORAGE", "result=on pct=%d status=%s", bat.cap, bat.status);
}
static void usb_leave(const char *why)
{
    L("USB : sortie du mode stockage (%s)", why);
    usb_storage_off();
    int ok = 0;
    for (int i = 0; i < 10 && !(ok = sd_mount() == 0); i++) usleep(500000);
    cover_quiesce(0);
    audio_lock(0);
    usb_st = U_IDLE;
    ui_usb_mode(0);
    pwrlog_note(time(NULL), "USB_STORAGE", "result=off reason=%s card=%s usb_online=%d ac_online=%d port=%s status=%s", why, ok ? "mounted" : "not_mounted",
                bat.usb_online, bat.ac_online, bat.usb_state, bat.status);
    if (ok && chg_mode) ;                     /* charge mode: no scan, the next normal start does it */
    else if (ok) {
        scan_start(scan_roots, n_scan_roots, ui_lib());
        ui_toast(tr("Carte SD rétablie, analyse…"));
    } else ui_toast(tr("Carte SD non montée"));
}
static void dac_enter(void)
{
    L("USB : passage en mode DAC");
    ui_usb_prompt(0);
    audio_lock(1);                           /* no more local playback; volume commands are still accepted */
    persist(1);
    astatus_t s;
    audio_get_status(&s);
    if (s.att < 90) audio_vol_set(90);       /* the sound of the computer is not normalized: never enter louder than 90 */
    if (dac_start()) {
        audio_lock(0);
        usb_st = U_IDLE; usb_dismissed = 1;
        ui_toast(tr("Mode DAC impossible"));
        return;
    }
    usb_st = U_DAC;
    ui_dac_mode(1);
    activity();
    pwrlog_note(time(NULL), "USB_DAC", "result=on");
}
static void dac_leave(void)
{
    L("USB : sortie du mode DAC");
    pwrlog_note(time(NULL), "USB_DAC", "result=off");
    dac_stop();
    audio_lock(0);
    usb_st = U_IDLE; usb_dismissed = 1;      /* no new prompt as long as the cable stays plugged in */
    ui_dac_mode(0);
}
void app_dac_quit(void) { if (usb_st == U_DAC) dac_leave(); }
void app_usb_choice(int mode)
{
    if (usb_st != U_PROMPT) return;
    if (mode == 2) dac_enter();
    else if (mode) usb_enter();
    else { usb_st = U_IDLE; usb_dismissed = 1; ui_usb_prompt(0); L("USB : ignore (charge seule)"); }
    pwrlog_note(time(NULL), "USB_CHOICE", "%s", mode == 2 ? "dac" : mode ? "storage" : "ignore");
}
static void usb_check(void)
{
    double now = mono();
    int cfg = !strcmp(bat.usb_state, "CONFIGURED");
    int plugged = usbchg_cable(bat.usb_online, bat.ac_online, bat.usb_state);    /* a computer that enumerated the port counts */
    static int l_on = -1, l_ac = -1;
    static char l_st[16] = "?";
    if (l_on != bat.usb_online || l_ac != bat.ac_online || strcmp(l_st, bat.usb_state)) {           /* each change, to the card */
        pwrlog_note(time(NULL), "USB", "usb_online=%d ac_online=%d port=%s mode=%s status=%s pct=%d%s", bat.usb_online, bat.ac_online, bat.usb_state,
                    usb_st == U_STORAGE ? "storage" : usb_st == U_DAC ? "dac" : usb_st == U_PROMPT ? "prompt" : "none", bat.status, bat.cap, chg_mode ? " charge_mode=1" : "");
        l_on = bat.usb_online; l_ac = bat.ac_online;
        snprintf(l_st, sizeof l_st, "%s", bat.usb_state);
    }
    if (plugged) usb_gone = 0;
    else if (!usb_gone) usb_gone = now;
    int gone = usbchg_unplug_off(usb_gone, now);                       /* 2 s without a cable: a flicker of the charger is not an unplug */
    if (usb_st == U_IDLE && cfg && !usb_dismissed) {
        usb_st = U_PROMPT;
        ui_usb_prompt(1);
        wake();                                  /* plugging in turns the screen on (intended) */
        L("USB : ordinateur detecte -> invite Stockage");
        pwrlog_note(time(NULL), "USB_PROMPT", "computer=1%s", chg_mode ? " charge_mode=1" : "");
    } else if (usb_st == U_PROMPT && !plugged) {
        usb_st = U_IDLE;
        ui_usb_prompt(0);
        L("USB : cable retire (invite fermee)");
    } else if (usb_st == U_STORAGE && gone) {
        usb_leave("cable_removed");
    } else if (usb_st == U_DAC && gone) {
        dac_leave();
    }
    if (!plugged && !cfg) usb_dismissed = 0;
    /* a computer that did not enumerate the port (cable plugged in while the device was off): once per plug, the port
     * is reconnected, as if the cable had been plugged in again. Nothing happens with a charger, it only costs a line in the log. */
    static double t_wait;
    static int reconnected;
    if (!plugged) { t_wait = 0; reconnected = 0; }
    else if (bat.usb_online && !cfg && usb_st == U_IDLE && !reconnected) {
        if (!t_wait) t_wait = now;
        else if (now - t_wait >= 8.0) {
            char g[96];
            usb_gadget_state(g, sizeof g);
            reconnected = 1;
            int r = usb_reconnect();
            pwrlog_note(time(NULL), "USB_RECONNECT", "after=%.0fs %s result=%s", now - t_wait, g, r ? "error" : "ok");
        }
    } else t_wait = 0;
    if (chg_mode && gone && usb_st == U_IDLE && !quit) power_off_self("charge_unplugged", "charge_mode");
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

/* ------------------------------------------------------------------ inputs */
static int fd_touch = -1, fd_adc = -1, fd_gpio = -1;
static int tx, ty, tdown, touch_ignore;

static void touch_read(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    int x = tx * (SW - 1) / 360, y = ty * (SH - 1) / 480;     /* raw touch = frame of the case [V §12] */
    d->point.x = x < 0 ? 0 : x > SW - 1 ? SW - 1 : x;
    d->point.y = y < 0 ? 0 : y > SH - 1 ? SH - 1 : y;
    d->state = (tdown && !touch_ignore) ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

/* finger down on the screensaver: LVGL does not see it; only a swipe up counts */
static int sg_on, sg_x, sg_y;                    /* 1: down, position not known yet; 2: tracking */
static void saver_down(void)
{
    if (ui_saver_on() == 2) { if (!ui_vol_shown()) { touch_ignore = 1; sg_on = 1; } }   /* volume panel above it: normal touch */
    else ui_saver_stop();                        /* not shown yet: normal touch, the screensaver is cancelled */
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
            if (e.value && ui_swipe_guard()) touch_ignore = 1;    /* contact that bounces right after a swipe back */
            if (e.value && !screen_on) touch_ignore = 1;          /* screen off: the finger is ignored (does not wake, does not click) */
            if (e.value && screen_on) saver_down();               /* screensaver: the finger only serves to close it by swiping */
            if (!e.value) { saver_gest(1); touch_ignore = 0; }
            tdown = e.value;
            if (e.value) activity();
        } else if (e.type == EV_SYN) saver_gest(0);               /* position of the complete frame */
    }
}

/* touch injection for the tests (FIFO ctl: tap x y | drag x0 y0 x1 y1 ms): same path as the real touch */
static struct { int on, x0, y0, x1, y1; double t0, dur; } inj;
static void inject_start(int x0, int y0, int x1, int y1, int ms)
{
    inj.on = 1; inj.x0 = x0; inj.y0 = y0; inj.x1 = x1; inj.y1 = y1; inj.t0 = mono(); inj.dur = ms / 1000.0;
    tx = x0; ty = y0; tdown = 1; touch_ignore = !screen_on; if (screen_on) saver_down(); activity();   /* like the real touch: screen off = finger ignored */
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

/* Power, screen off: the chosen screensaver serves as the lock screen; without one, the previous screen comes back */
static void saver_off(void)
{
    if (usb_st == U_IDLE && !chg_mode) ui_saver_arm(); else ui_saver_stop();
}
static void wake_lock(void)
{
    if (screen_on || usb_st != U_IDLE || !ui_saver_lock()) { wake(); return; }
    last_act = mono();
    lock_on = 1;
    panel_stale = 1;                             /* backlight after its 1st picture: the previous screen must not appear */
    screen_set(1);
}

static int vol_dir, power_down;
static double vol_next, power_t;
static void vol_apply(int dir)
{
    audio_vol_step(dir);
    activity();
    usleep(2000);                    /* lets the engine apply before the state is read again */
    ui_vol_flash();
}

static double boottime(void);
static double last_key;                  /* last button, headphones included (clock of boottime()) */
static void keys_drain(int fd)
{
    struct ev32 e;
    while (fd >= 0 && read(fd, &e, sizeof e) == (ssize_t)sizeof e) {
        if (e.type != EV_KEY || e.value == 2) continue;
        if (chg_mode && e.code != KEY_POWER) continue;                  /* charge mode: only Power */
        int dn = e.value == 1;
        last_key = boottime();
        switch (e.code) {
        case KEY_POWER:
            if (dn) { power_down = 1; power_t = mono(); }
            else if (power_down) {
                power_down = 0;
                if (mono() - power_t < 1.0) { if (screen_on) screen_set(0); else if (chg_mode) wake(); else wake_lock(); }
            } else if (!screen_on && mono() - last_wake < 2.0) wake_lock();   /* coming out of deep sleep: only the release may arrive */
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

/* ---------------------------------------------- earphone buttons */
/* Wired: /dev/input/event0 (earpods_adc), silent as long as earpods_adc_sw is 0.
 * Bluetooth: bluetoothd (AVRCP) creates a virtual keyboard when the headphones connect. */
#define WIRE_SW "/sys/devices/platform/earpods_adc.0/earpods_adc/earpods_adc_sw"
static int fd_wire = -1, fd_avrcp = -1, avrcp_tries, seek_dir;
static double avrcp_next, seek_next, seek_end;

static void wire_switch(int on)
{
    int f = open(WIRE_SW, O_WRONLY | O_CLOEXEC);
    const char *v = on ? "on" : "off";                   /* the driver only accepts "on" (read back as "1") */
    if (f < 0 || write(f, v, strlen(v)) < 0) L("telecommande filaire : %s", strerror(errno));
    if (f >= 0) close(f);
}
static void avrcp_scan(void)
{
    for (int n = 7; fd_avrcp < 0 && n < 16; n++) {      /* event0 to event6: the device itself */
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
    if (s.state == AS_IDLE || !s.dur_ms) return;        /* radio: nothing to skip */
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
        last_key = boottime();
        L("%s : touche %d %s", src, e.code, dn ? "enfoncee" : "relachee");
        switch (e.code) {
        case KEY_PLAYPAUSE:
        case KEY_PLAYCD:                                 /* some headphones (Jabra) send "play" to pause as well */
        case KEY_PLAY: if (dn) audio_toggle(); break;
        case KEY_PAUSECD:
        case KEY_PAUSE:
        case KEY_STOPCD: if (dn) audio_pause(); break;
        case KEY_NEXTSONG: if (dn) audio_next(); break;
        case KEY_PREVIOUSSONG: if (dn) audio_prev(); break;
        case KEY_FASTFORWARD:
        case KEY_REWIND:                                 /* 10 s, repeated as long as the button is held */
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
    if (*fd >= 0 && r < 0 && errno != EAGAIN) {          /* headphones disconnected: the virtual keyboard disappears */
        L("%s : disparue", src);
        close(*fd);
        *fd = -1;
        seek_dir = 0;
        vol_dir = 0;
    }
}


/* ---------------------------------------------- control through a FIFO (tests) */
/* capture of the current picture (RAM copy of the screen, turned upright): BGRX 360x480, for checks outside the device */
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
    else if (!strcmp(line, "setrq") && arg) app_set_rq(atoi(arg));                  /* test: "Online" settings */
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
    else if (!strcmp(line, "wfadd") && arg) {                 /* test: "ssid|password" (without a password: open network) */
        char *pw = strchr(arg, '|');
        if (pw) *pw++ = 0;
        L("ctl: wfadd -> %d", wifi_add(arg, pw));
    }
    else if (!strcmp(line, "wfforget") && arg) L("ctl: wfforget -> %d", wifi_forget(atoi(arg)));
    else if (!strcmp(line, "btroute")) { audio_set_bt(arg && strcmp(arg, "off") ? arg : NULL); L("ctl: btroute %s", arg ? arg : "off"); }   /* test: address, TEST (aplay -> local DAC) or off */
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
    else if (!strcmp(line, "btcaps") && arg) btcaps_fake(atoi(arg));                                       /* test: codec mask of the fake headphones */
    else if (!strcmp(line, "filter") && arg) { audio_set_filter(atoi(arg)); app_save_req(); }              /* trial: 0 sharp, 1 slow, 2 minimum phase */
    else if (!strcmp(line, "btcodec") && arg) { audio_set_bt_codec(atoi(arg)); app_save_req(); }          /* test: 0 auto, 1 SBC, 2 AAC, 3 aptX, 4 LDAC */
    else if (!strcmp(line, "wfset") && arg) L("ctl: wfset -> %d", wifi_set(atoi(arg)));
    else if (!strcmp(line, "playall") && lib && lib->ntr) audio_play_queue(lib, lib->by_title, lib->ntr, arg ? atoi(arg) : 0);
    else if (!strcmp(line, "playrep") && arg && lib) {      /* playrep <file>|<n>: n copies of the track (long test, gapless) */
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
/* page cache: emptied at rest when free memory is low (the cache makes the memory look full) */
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
        case 'L': opt_splash = atof(optarg); break;     /* trial: show the startup logo for N seconds */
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
    lg = fopen(opt_log, "a");                   /* append: the writes start again from the beginning after truncation */
    if (!lg) { perror(opt_log); return 1; }
    setvbuf(lg, NULL, _IOLBF, 0);
    signal(SIGINT, onsig); signal(SIGTERM, onsig); signal(SIGHUP, onsig); signal(SIGPIPE, SIG_IGN);
    int relang = 0;                             /* relaunched after a language change (see app_set_lang) */
    { const char *e = getenv("HIBYUI_RELANG"); if (e) { relang = atoi(e); unsetenv("HIBYUI_RELANG"); } }
    int from_chg = 0;                           /* relaunched by Power held in charge mode: a normal start */
    { const char *e = getenv("HIBYUI_FROMCHG"); if (e) { from_chg = 1; unsetenv("HIBYUI_FROMCHG"); } }
    { const char *e = getenv("HIBYUI_TOCHG"); if (e) { chg_off = atoi(e); unsetenv("HIBYUI_TOCHG"); } }      /* turned off with the cable in */
    {   /* charge-only mode: turned on by the cable itself (not a restart of the interface, a reboot or an update) */
        char id[48], why[32];
        boot_id(id);
        pl_open_t o = {.data_dir = DATA_DIR, .boot_log = DIAG_DIR "/boot.log", .boot_id = id};
        int same = pwrlog_peek(&o, why, sizeof why), src = sys_poweron_src();
        bat_t b;
        memset(&b, 0, sizeof b);
        sys_battery(&b);
        int cable = usbchg_cable(b.usb_online, b.ac_online, b.usb_state);
        chg_mode = chg_off || (!relang && !from_chg && usbchg_charge_start(src == PB_USB, same == 1, same < 0 ? NULL : why, cable));
        L("demarrage : source=%s, meme boot=%d, arret precedent=%s, cable=%d (usb=%d ac=%d %s) -> %s", src == PB_USB ? "cable" : src == PB_OTHER ? "bouton" : "?", same,
          same < 0 ? "?" : why[0] ? why : "-", cable, b.usb_online, b.ac_online, b.usb_state, chg_mode ? "MODE CHARGE" : from_chg ? "demarrage normal (sortie du mode charge)" : "demarrage normal");
    }
    {
        double hold = relang || chg_mode ? 0 : opt_splash >= 0 ? opt_splash : since_boot() < SPLASH_UPTIME || from_chg ? SPLASH_S : 0;
        if (hold > 0 && splash_show()) {
            last_pan = mono() + hold - PRESENT_GUARD_S;   /* present() will wait for the end before sending the first view */
            L("logo de demarrage : %.1f s", hold);
        }
    }
    mkdir(DATA_DIR, 0755);
    /* persistent state: cap, volume, sleep (the command line has priority for -C / -S) */
    pstate_t ps;
    state_load(&ps);
    opt_lang = ps.valid && ps.lang >= 0 && ps.lang < LANG_N ? ps.lang : LANG_DEFAULT;
    i18n_set(opt_lang);                         /* before any text: views, messages, online lists */
    lib_set_skip_the(ps.valid ? ps.skip_the : 0);
    if (ps.valid && ps.bl >= 1 && ps.bl <= 255 && !opt_bl_set) opt_bl = ps.bl;
    clk_init(ps.valid ? ps.tz : 0, ps.valid ? (time_t)ps.t_known : 0);
    net_set_auto_ntp(ps.valid ? ps.ntp_auto : 1);
    net_set_sleep_off(ps.valid ? ps.wf_slp : 0);
    bt_init();
    if (chg_mode) { bt_boot_hold(); light0 = sys_light(); }
    if (chg_off) usb_dismissed = 1;                     /* the computer was already there: no question for a device that was just turned off */
    usb_gadget_init();
    char usb_g0[96];
    usb_gadget_state(usb_g0, sizeof usb_g0);            /* as found at startup, for the log */
    if (ps.valid) { dsp_set_rg_mode(ps.rg_mode); dsp_set_eq(ps.eq_on, ps.eq_pre, ps.eq_c); dsp_magic_load(ps.eq_magic, ps.eqm_on, ps.eqm_pre); }
    rec_load();
    if (opt_cap < 0) opt_cap = ps.valid && ps.cap >= 0 ? ps.cap : DEFAULT_CAP;
    if (opt_cap > 255) opt_cap = 255;
    if (ps.valid && ps.att >= 0 && !opt_norestore) opt_start = ps.att;       /* saved volume (never louder than the cap) */
    if (ps.valid && ps.att_bt < 0 && opt_start < 90) opt_start = 90;         /* up to build 008 it could be the Bluetooth volume: once, not louder than 90 on the jacks */
    if (opt_start > 255) opt_start = 255;
    if (opt_start < opt_cap) opt_start = opt_cap;
    sleep_min = opt_sleep >= 0 ? opt_sleep : ps.valid ? ps.sleep_min : 0;
    auto_off = ps.aoff < 0 ? 30 : ps.aoff;
    if (ps.aoff < 0 && opt_sleep < 0 && !sleep_min) {          /* first time with this setting: savings enabled, can be changed afterwards */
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
    save_req = 0;                                  /* these calls are not changes made by the user */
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
    if (chg_off == 2) { bl_write(0); screen_on = 0; panel_stale = 1; }      /* off by itself: no light in the night, Power shows the charging screen */
    else bl_write(opt_bl);
    L("retroeclairage : origine=%d -> %d", bl_orig, opt_bl);

    fd_touch = open("/dev/input/event2", O_RDONLY | O_NONBLOCK);
    fd_adc = open("/dev/input/event1", O_RDONLY | O_NONBLOCK);
    fd_gpio = open("/dev/input/event6", O_RDONLY | O_NONBLOCK);
    wire_switch(1);
    fd_wire = open("/dev/input/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    avrcp_scan();                                        /* headphones already connected at launch */

    /* library (previous index) then incremental scan in the background */
    double t0 = mono();
    lib_t *lib = lib_load_index(INDEX_FILE);
    L("index : %s en %.0f ms (%d pistes)", lib ? "charge" : "absent", (mono() - t0) * 1e3, lib ? lib->ntr : 0);

    /* audio */
    if (audio_init(opt_start, opt_cap, opt_rt)) { L("audio_init a echoue"); bl_write(bl_orig); return 1; }
    if (ps.valid) audio_set_bt_att(ps.att_bt);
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

    /* msyh (latin, kana) first; default.otf (ideographs) as a complement, also for music titles in every language.
     * In Chinese and Japanese it is the opposite, so that kana and ideographs have the same design. Montserrat carries the symbols. */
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
    if (chg_mode) {
        lv_font_t *big = d1 ? make_font(d1, n1, NULL, 0, 88, 16, &lv_font_montserrat_28) : NULL;
        ui_charge(big);
    }
    if (ps.valid && !opt_norestore && !chg_mode) {          /* charge mode: no queue, no playback */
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
            n = done ? 0 : queue_load(&qi, &qr, &sig);         /* file in the earlier format */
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
        if (relang ? relang == 2 : resume_boot && opt_autoplay) {          /* last source: the saved radio, otherwise the restored track */
            int r = radio_last_get();
            if (r >= 0) { L("reprise : radio %s", radio_station(r)->id); audio_play_station(r); }
            else if (restored) { L("reprise : musique locale"); audio_resume(); }
        }
    }
    last_wake = mono();
    if (opt_scan && !chg_mode) scan_start(roots, nroots, lib);
    if (from_chg && access(DATA_DIR "/nowifi", F_OK)) wifi_set(1);     /* the launch script had started it; charge mode turned it off */
    last_act = mono();
    ctl_init();

    struct pollfd pf[12];
    int np = 0;
    int idx_touch = -1, idx_adc = -1, idx_gpio = -1, idx_au = np, idx_cv, idx_sc;
    pf[np++] = (struct pollfd){audio_event_fd(), POLLIN, 0};
    idx_cv = np; pf[np++] = (struct pollfd){cover_event_fd(), POLLIN, 0};          /* -1 until started: ignored */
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
    pl_start(relang, from_chg);
    pwrlog_note(time(NULL), "USB_AT_START", "%s usb_online=%d ac_online=%d%s", usb_g0, bat.usb_online, bat.ac_online, chg_mode ? " charge_mode=1" : "");
    pwrlog_note(time(NULL), "LIGHT_AT_START", "pattern=%d axp32=%02x", chg_mode ? light0 : sys_light(), (unsigned)sys_axp_reg(0x32) & 0xff);     /* who lights what: not settled yet */
    if (chg_mode) pwrlog_note(time(NULL), "CHARGE_MODE", "start pct=%d mv=%d status=%s light=%d%s", bat.cap, bat.mv, bat.status, sys_light(), chg_off ? " by=off_while_plugged" : "");
    double idle_since = boottime();
    int rtc_ko = 0, wake_todo = 0;        /* wake_todo: woken by the alarm, network and Bluetooth not turned on again yet */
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
        if (avrcp_tries && mono() >= avrcp_next) {       /* mdev creates the node a little after the kernel announces it */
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
            if (ev & EVT_POWER) { bat_refresh(); pwrlog_tick(time(NULL), mono(), pl_now()); if (ev & EVT_USB) usb_check(); else if (usb_st == U_STORAGE || usb_st == U_PROMPT || usb_st == U_DAC || chg_mode) usb_check(); }
            if (ev & (EVT_SD_ADD | EVT_SD_REMOVE)) sd_event(ev);
        }
        if (pf[idx_ctl].revents & POLLIN) ctl_read();
        if (net_tick(screen_on)) ui_net_event();
        if (bt_tick()) ui_bt_event();
        bt_diag(mono());
        (void)idx_touch; (void)idx_adc; (void)idx_gpio;
        now = mono();
        if (vol_dir && now >= vol_next) { vol_apply(vol_dir); vol_next = now + 0.12; }
        if (power_down && now - power_t >= 1.0 && chg_mode) {          /* charge mode: start the player (relaunch) */
            power_down = 0;
            L("Power long : sortie du mode charge");
            pwrlog_note(time(NULL), "CHARGE_MODE", "end by=power_button pct=%d", bat.cap);
            chg_exit = relaunch = 1; quit = 1;
        }
        if (power_down && now - power_t >= 1.0) { power_down = 0; L("Power long : menu"); wake(); ui_power_menu(); }
        if (chg_mode) {
            static double t_wf;                               /* Wi-Fi: the launch script started it, it stays off while charging */
            if (net_wifi()->state != WF_OFF && now - t_wf >= 20.0) { t_wf = now; wifi_set(0); }
            static double t_bt;                               /* Bluetooth: normally off already */
            if (bt_status()->state == BTS_ON && now - t_bt >= 20.0) { t_bt = now; bt_power(0); }
        }
        static double t_gone;                                 /* cable gone: checked every second until the decision (2 s) */
        if (usb_gone > 0 && (chg_mode || usb_st == U_STORAGE || usb_st == U_DAC) && now - t_gone >= 1.0) { t_gone = now; bat_refresh(); usb_check(); }
        static double t_jack;
        if (now - t_jack >= 0.4) {                        /* new 3.5 mm cable: headphones or line output? not while woken by the alarm */
            t_jack = now;
            int a = usb_st != U_IDLE || chg_mode ? 0 : power_down || wake_todo ? 1 : audio_jack_ask();
            if (a == 2 && ui_jack_ask()) { audio_jack_asked(); wake(); L("prise 3,5 : question"); }
            else if (!a) ui_jack_ask_close();
        }
        if (screen_on && !ui_saver_on()) lock_on = 0;
        if (screen_on && opt_idle > 0 && now - last_act > (chg_mode && usb_st == U_IDLE ? 10 : opt_idle)) {
            if (ui_saver_on()) { if (lock_on || now - last_act > opt_idle + ui_saver_cfg()->min * 60) screen_set(0); }
            else { if (usb_st != U_IDLE || chg_mode || !ui_saver_start()) screen_set(0); }
        }
        {
            astatus_t s;
            audio_get_status(&s);
            btbus_player_state(s.state == AS_PLAYING);
            /* last source (USB storage mode cuts the radio without making it forgotten) and heard titles */
            static int seen_radio;
            static char seen_title[sizeof s.path];
            if (s.radio != seen_radio && !s.locked) {
                radio_last_set(s.radio - 1);
                const station_t *x = radio_station(s.radio - 1);
                if (x && !strncmp(x->id, "rb-", 3)) rb_click(x->id + 3);      /* the directory counts the listenings */
                seen_radio = s.radio;
            }
            if (s.radio && s.rsong && strcmp(s.path, seen_title)) {
                snprintf(seen_title, sizeof seen_title, "%s", s.path);
                radio_hist_add(s.radio - 1, s.rsong == 1 ? s.artist : "", s.title);
            }
            nv_play_tick(s.path, s.state == AS_PLAYING && !s.radio, s.pos_ms, s.dur_ms);     /* listenings reported to Navidrome */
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
            /* automatic power off: nothing has happened for auto_off minutes, sleep included */
            dlstat_t dl;
            dl_status(&dl);
            int busy = 0;
            if (screen_on || s.state == AS_PLAYING || chg_mode || usb_st != U_IDLE || scan_busy() || s.locked || dl.active || power_down) busy = 1;   /* the cable alone no longer keeps it on (build 016) */
            idle_since = slp_since(idle_since, boottime(), busy, last_key);
            if (!wake_todo && !slp_due(idle_since, boottime(), sleep_min)) { net_wake_restore(); bt_sleep_cancel(); }   /* sleep given up after the cut: turn everything on again */
            double off_in = auto_off > 0 ? auto_off * 60.0 - (boottime() - idle_since) : 1e9;
            if (off_in <= 0 && now - last_wake >= 3.0 && !quit) power_off_self("auto_off", "idle_timer");      /* 3 s: the button that may have woken the device goes first */
            if (wake_todo && !quit && (screen_on || off_in > 5)) { wake_todo = 0; net_wake_restore(); bt_wake(); }      /* in the end, no power off */
            /* deep sleep: screen off, nothing playing, no cable, no scan, and no button for sleep_min minutes */
            if (sleep_min > 0 && !quit && !(auto_off > 0 && (rtc_ko || off_in < 60)) && !screen_on && usb_st == U_IDLE && s.state != AS_PLAYING && !bat.usb_online && !bat.ac_online &&
                !scan_busy() && !s.locked && slp_due(idle_since, boottime(), sleep_min) && now - last_wake >= 20.0 && !power_down && bt_sleep_ready() && net_sleep_ready()) {
                double dur = 0;
                L("veille : echo mem (batterie %d%%)", bat.cap);
                int alarm = auto_off > 0 ? (int)off_in + 1 : 0;
                if (alarm && sys_rtc_alarm(alarm)) {       /* without a wake-up, the power off would never happen: stay waiting, screen off */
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
                audio_woken();
                panel_stale = 1;
                if (!opt_blank) fb_blank(0);
                bat_refresh();
                if (alarm && !r && dur > alarm + 30) rtc_ko = 1;          /* alarm accepted but without effect */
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
            bat_refresh();
            L("batterie : %d%% (noyau %d%%) %d mV axp=%04x %d mA etat=%s usb=%d ac=%d usb_state=%s", bat.cap, bat.raw, bat.mv, bat.axp, bat.ma, bat.status, bat.usb_online, bat.ac_online, bat.usb_state);
            tk0 = tk1; sb0 = sb1; st0 = st1; t_stat = now;
            ui_scan_tick();
        }
    }

    static const char *const why[] = {"", " : extinction", " : redemarrage", " : mise a jour du firmware", " : retour a HiBy"};
    L("arret demande%s", why[pwr_req]);
    bat_t nb;                                   /* is the cable there now? Not in bat: its level is the corrected one, for the log */
    sys_battery(&nb);
    int to_chg = !pwr_dry && usbchg_off_to_charge(pwr_req == PW_OFF, chg_mode, usbchg_cable(nb.usb_online, nb.ac_online, nb.usb_state)) ? pwr_why ? 2 : 1 : 0;
    if (chg_mode && light0 >= 0) sys_light_set(light0);       /* back to how it was found */
    persist(1);
    if (usb_st == U_STORAGE) { usb_storage_off(); sd_mount(); }
    if (usb_st == U_DAC) dac_stop();
    pl_stop();
    audio_shutdown();
    unlink(CTL_FIFO);
    net_wake_restore();
    wire_switch(0);                             /* as at startup */
    present();                                  /* last picture waiting (guard respected) */
    memset(shadow, 0, (size_t)SH * stride);
    dx1 = 0; dx2 = SW - 1; dy1 = 0; dy2 = SH - 1; dirty = 1;
    { double w = present_wait(); if (w > 0) usleep((useconds_t)(w * 1e6) + 500); }
    present();
    usleep(40000);                              /* lets the transfer finish before cutting */
    if (to_chg) {                               /* headphones released as by a real power off; the choice of the user is kept */
        double t = mono();
        while (mono() - t < 3 && !bt_sleep_ready()) { bt_tick(); usleep(50000); }
    }
    if (to_chg || (relaunch && !pwr_req)) {     /* same process, same command line: the launch script sees nothing */
        L("relance de l'interface");
        fclose(lg);
        for (int fd = 3; fd < 1024; fd++) close(fd);
        if (to_chg) setenv("HIBYUI_TOCHG", to_chg == 2 ? "2" : "1", 1);
        else if (chg_exit) setenv("HIBYUI_FROMCHG", "1", 1);
        else setenv("HIBYUI_RELANG", relaunch == 2 ? "2" : "1", 1);
        char self[256];                         /* the real path: the process keeps its name (killall, logs) */
        ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
        if (k > 0) { self[k] = 0; execv(self, argv); }
        execv("/proc/self/exe", argv);          /* file replaced in the meantime */
        return 1;                               /* abnormal exit: the launch script restarts the interface */
    }
    if (pwr_req == PW_UPDATE) {                 /* the kernel restarts without going through init: release the card here */
        scan_abort();
        for (int k = 0; k < 300 && scan_busy(); k++) usleep(10000);
        cover_quiesce(1);
        if (sd_mounted() && sd_umount(0)) { L("carte occupee : demontage differe"); sd_umount(1); }
    }
    if (pwr_req && pwr_dry) L("essai a blanc : aucune commande lancee");
    else if (pwr_req) {                         /* screen left off; init does the rest (rcK, unmounting the disks) */
        const char *cmd = pwr_req == PW_OFF ? "/sbin/poweroff" : "/sbin/reboot";
        bl_write(0);
        sync();
        if (pwr_req == PW_UPDATE) {             /* like the HiBy menu: the recovery reads r3.upt on the card */
            L("echo recovery > /proc/jz/reset/reset");
            fflush(lg);
            int fd = open("/proc/jz/reset/reset", O_WRONLY);
            if (fd < 0 || write(fd, "recovery\n", 9) != 9) L("recovery : %s", strerror(errno));
            if (fd >= 0) close(fd);
            sleep(5);                           /* still there: ordinary restart */
        }
        L("%s", cmd);
        fflush(lg);
        execl(cmd, cmd, (char *)NULL);
        L("%s : %s", cmd, strerror(errno));
    }
    if (bl_orig >= 0) bl_write(bl_orig);
    L("retroeclairage restaure a %d, fin", bl_orig);
    fclose(lg);
    return pwr_req != 0;                        /* 1: the shutdown command could not be run */
}
