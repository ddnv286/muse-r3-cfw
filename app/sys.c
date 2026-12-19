/* sys.c: battery, kernel events (uevent), SD card, USB storage mode (android_usb), sleep, persistent state.
 * Writes: /data/hibyui (state), sysfs android_usb (storage mode), /sys/power/state (sleep, optional), mount/umount of /mnt/sd_0.
 * Never /dev/mtd*, never /ui_data. */
#define _GNU_SOURCE
#include "app.h"
#include "pwrlog.h"
#include "themes.h"
#include "i18n.h"
#include <stdio.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <linux/netlink.h>

#define PS "/sys/class/power_supply/"
#define USBG "/sys/class/android_usb/android0/"
#define SD_MNT "/mnt/sd_0"

static int rd_str(const char *p, char *b, size_t n)
{
    int f = open(p, O_RDONLY);
    b[0] = 0;
    if (f < 0) return -1;
    ssize_t r = read(f, b, n - 1);
    close(f);
    if (r < 0) r = 0;
    b[r] = 0;
    char *e = strchr(b, '\n');
    if (e) *e = 0;
    return 0;
}
static int rd_int(const char *p, int def)
{
    char b[32];
    if (rd_str(p, b, sizeof b) || !b[0]) return def;
    return atoi(b);
}
static int wr_str(const char *p, const char *s)
{
    int f = open(p, O_WRONLY);
    if (f < 0) return -1;
    ssize_t r = write(f, s, strlen(s));
    int e = errno;
    close(f);
    if (r < 0) { errno = e; return -1; }
    return 0;
}

/* ------------------------------------------------------------------ battery */
#define AXP "/sys/class/axppower/"
/* four registers of the power chip (AXP20x layout) from reg on. Writing a number below 0x100 to axpreg only selects the register;
 * a larger one would write to the chip: never do it. */
static int axp_rd4(unsigned reg, unsigned v[4])
{
    char b[128];
    unsigned a[4];
    snprintf(b, sizeof b, "%x", reg & 0xff);
    if (wr_str(AXP "axpreg", b) || rd_str(AXP "axpregs", b, sizeof b)) return -1;
    if (sscanf(b, "REG[%x]=%x,REG[%x]=%x,REG[%x]=%x,REG[%x]=%x", a, v, a + 1, v + 1, a + 2, v + 2, a + 3, v + 3) != 8) return -1;
    return a[0] == reg ? 0 : -1;
}
void sys_battery(bat_t *b)
{
    memset(b, 0, sizeof *b);
    b->cap = rd_int(PS "battery/capacity", -1);
    b->mv = rd_int(PS "battery/voltage_now", 0) / 1000;
    b->ma = rd_int(PS "axp_battery/current_now", 0) / 1000;
    b->chip = -1;
    unsigned r[4];
    if (!axp_rd4(0x00, r) && (r[1] & 0x20)) {                  /* 0x01: bit 5 battery present, bit 6 charging */
        b->chip = r[1] >> 6 & 1;
        b->axp = (int)(r[0] << 8 | r[1]);
        /* measured by the chip now: the driver's current_now above keeps one old value for hours. + into the battery, - out of it */
        if (!axp_rd4(0x7a, r)) b->ma = (int)((r[0] << 4 | (r[1] & 0x0f)) / 2) - (int)((r[2] << 5 | (r[3] & 0x1f)) / 2);
    }
    b->usb_online = rd_int(PS "usb/online", 0);
    b->ac_online = rd_int(PS "ac/online", 0);
    rd_str(PS "battery/status", b->status, sizeof b->status);
    rd_str(USBG "state", b->usb_state, sizeof b->usb_state);
    b->valid = b->cap >= 0;
}

/* light of the device: pattern stored in the kernel, 0 off. -1: not there */
#define LIGHT "/sys/bus/i2c/devices/i2c-1/1-0030/led_pattern"
int sys_light(void) { return rd_int(LIGHT, -1); }
int sys_light_set(int pattern)
{
    char b[8];
    snprintf(b, sizeof b, "%d", pattern);
    return wr_str(LIGHT, b);
}
int sys_axp_reg(unsigned reg)                                  /* one register of the power chip, read only; -1 unreadable */
{
    unsigned r[4];
    return axp_rd4(reg, r) ? -1 : (int)r[0];
}

int sys_poweron_src(void)
{
    char b[16];
    rd_str("/sys/class/axppower/axppoweron_type", b, sizeof b);
    return !strcmp(b, "VBUS") ? PB_USB : !strcmp(b, "KEY") ? PB_OTHER : PB_UNKNOWN;
}
int sys_rtc_alarm(int s)
{
    static const char f[] = "/sys/class/rtc/rtc0/wakealarm";
    char v[16];
    int r = wr_str(f, "0");                  /* an alarm already set would make the new one refused */
    if (s <= 0 || r) return r;
    snprintf(v, sizeof v, "+%d", s);
    return wr_str(f, v);
}

/* ------------------------------------------------------------------- uevent */
int sys_uevent_open(void)
{
    int s = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
    if (s < 0) return -1;
    int rcv = 64 * 1024;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof rcv);
    struct sockaddr_nl a = {.nl_family = AF_NETLINK, .nl_pid = (unsigned)getpid(), .nl_groups = 1};
    if (bind(s, (struct sockaddr *)&a, sizeof a)) { close(s); return -1; }
    return s;
}

unsigned sys_uevent_read(int fd)
{
    unsigned m = 0;
    char buf[4096];
    for (;;) {
        ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
        if (n <= 0) break;
        buf[n] = 0;
        const char *sub = NULL, *act = NULL, *dev = NULL;
        for (char *q = buf; q < buf + n; q += strlen(q) + 1) {
            if (!strncmp(q, "SUBSYSTEM=", 10)) sub = q + 10;
            else if (!strncmp(q, "ACTION=", 7)) act = q + 7;
            else if (!strncmp(q, "DEVNAME=", 8)) dev = q + 8;
        }
        if (!sub || !act) continue;
        if (!strcmp(sub, "power_supply")) m |= EVT_POWER;
        else if (!strcmp(sub, "android_usb")) m |= EVT_USB | EVT_POWER;
        else if (!strcmp(sub, "input") && !strcmp(act, "add")) m |= EVT_INPUT;
        else if (!strcmp(sub, "block") && dev && !strncmp(dev, "mmcblk0", 7)) {
            if (!strcmp(act, "add")) m |= EVT_SD_ADD;
            else if (!strcmp(act, "remove")) m |= EVT_SD_REMOVE;
        }
    }
    return m;
}

/* ----------------------------------------------------------------------- SD */
static const char *sd_dev(void)
{
    if (access("/sys/block/mmcblk0/mmcblk0p1", F_OK) == 0) return "/dev/mmcblk0p1";
    if (access("/sys/block/mmcblk0", F_OK) == 0) return "/dev/mmcblk0";
    return NULL;
}
int sd_present(void) { return sd_dev() != NULL; }
int sd_mounted(void)
{
    FILE *f = fopen("/proc/mounts", "r");
    char l[256];
    int r = 0;
    if (!f) return 0;
    while (fgets(l, sizeof l, f)) if (strstr(l, " " SD_MNT " ")) { r = 1; break; }
    fclose(f);
    return r;
}
int sd_mount(void)
{
    if (sd_mounted()) return 0;
    const char *d = sd_dev();
    if (!d) { errno = ENODEV; return -1; }
    for (int i = 0; i < 20 && access(d, F_OK); i++) usleep(100000);       /* node created by mdev */
    mkdir(SD_MNT, 0755);
    if (mount(d, SD_MNT, "vfat", MS_RELATIME, "fmask=0022,dmask=0022,codepage=936,iocharset=utf8,shortname=mixed,errors=remount-ro")) {
        int e = errno;
        /* exFAT card: same mount as the original early_mount (mount -t vfat,exfat, without options) */
        if (mount(d, SD_MNT, "exfat", MS_RELATIME, NULL) == 0) {
            L("SD montee (exfat) : %s -> " SD_MNT, d);
            return 0;
        }
        L("mount %s : vfat %s, exfat %s", d, strerror(e), strerror(errno));
        return -1;
    }
    L("SD montee : %s -> " SD_MNT, d);
    return 0;
}
int sd_umount(int lazy)
{
    if (!sd_mounted()) return 0;
    sync();
    for (int i = 0; i < 50; i++) {
        if (umount(SD_MNT) == 0) { L("SD demontee"); return 0; }
        if (errno != EBUSY) break;
        usleep(100000);
    }
    int e = errno;
    if (lazy && umount2(SD_MNT, MNT_DETACH) == 0) { L("SD demontee (lazy) apres %s", strerror(e)); return 0; }
    L("umount : %s", strerror(e));
    errno = e;
    return -1;
}

/* ----------------------------------------------------- USB storage mode */
void usb_gadget_init(void)       /* after a cold start nothing is configured (HiBy did it): the host would see nothing */
{
    char f[64], en[8];
    if (rd_str(USBG "functions", f, sizeof f)) return;                                /* no gadget driver */
    if (f[0] && f[0] != '\n') {                                                       /* already set: is it enabled? */
        if (!rd_str(USBG "enable", en, sizeof en) && en[0] == '0') {
            int r = wr_str(USBG "enable", "1");
            L("USB : port deja configure (%s) mais coupe : active (%s)", f, r ? strerror(errno) : "ok");
        }
        return;
    }
    wr_str(USBG "enable", "0");
    wr_str(USBG "idVendor", "32bb");                            /* same values as the original player */
    wr_str(USBG "idProduct", "0101");
    wr_str(USBG "iManufacturer", "HiBy");
    wr_str(USBG "iProduct", "R3");
    int r = wr_str(USBG "functions", "mass_storage") | wr_str(USBG "enable", "1");
    L("USB : port configure en stockage (%s)", r ? strerror(errno) : "ok");
}
void usb_gadget_state(char *b, size_t n)
{
    char f[64], en[8], st[24];
    if (rd_str(USBG "functions", f, sizeof f)) snprintf(f, sizeof f, "?");
    if (rd_str(USBG "enable", en, sizeof en)) snprintf(en, sizeof en, "?");
    if (rd_str(USBG "state", st, sizeof st)) snprintf(st, sizeof st, "?");
    snprintf(b, n, "functions=%s enable=%s port=%s", f[0] ? f : "none", en, st);
}
int usb_reconnect(void)
{
    int r = wr_str(USBG "enable", "0");
    usleep(300000);
    r |= wr_str(USBG "enable", "1");
    L("USB : port reconnecte (%s)", r ? strerror(errno) : "ok");
    return r;
}
int usb_storage_on(void)
{
    if (sd_mounted()) { errno = EBUSY; return -1; }
    const char *d = access("/sys/block/mmcblk0", F_OK) == 0 ? "/dev/mmcblk0" : NULL;
    if (!d) { errno = ENODEV; return -1; }
    wr_str(USBG "f_mass_storage/lun/ro", "0");
    if (wr_str(USBG "f_mass_storage/lun/file", d)) { L("lun/file=%s : %s", d, strerror(errno)); return -1; }
    L("stockage USB : %s expose a l'hote", d);
    return 0;
}
int usb_storage_off(void)
{
    int r = wr_str(USBG "f_mass_storage/lun/file", "\n");
    if (r) L("lun/file (ejection) : %s", strerror(errno));
    else L("stockage USB : media ejecte");
    return r;
}

int usb_dac_on(void)             /* port as a DAC (HiBy uac_sa function): the host sees a sound card; /dev/uac_sa appears */
{
    wr_str(USBG "enable", "0");
    int r = wr_str(USBG "functions", "uac_sa");
    wr_str(USBG "f_uac_sa/string_assoc", "HiBy R3");           /* name seen by the host (driver default: "usb dac") */
    r |= wr_str(USBG "enable", "1");
    L("USB : port en DAC (%s)", r ? strerror(errno) : "ok");
    return r ? -1 : 0;
}
int usb_dac_off(void)            /* back to storage only */
{
    wr_str(USBG "enable", "0");
    int r = wr_str(USBG "functions", "mass_storage");
    r |= wr_str(USBG "enable", "1");
    L("USB : port remis en stockage (%s)", r ? strerror(errno) : "ok");
    return r ? -1 : 0;
}

/* ------------------------------------------------------------------- sleep */
int sys_suspend(double *dur)
{
    struct timespec a, b;
    clock_gettime(CLOCK_BOOTTIME, &a);
    sync();
    int r = wr_str("/sys/power/state", "mem");
    clock_gettime(CLOCK_BOOTTIME, &b);
    if (dur) *dur = (b.tv_sec - a.tv_sec) + (b.tv_nsec - a.tv_nsec) * 1e-9;
    return r;
}

/* ----------------------------------------------------------- persistent state */
#define STATE_FILE DATA_DIR "/state"
#define QUEUE_FILE DATA_DIR "/state.q"

long dir_bytes(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    long t = 0;
    while (d && (e = readdir(d))) {
        char p[300];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (!stat(p, &st) && S_ISREG(st.st_mode)) t += (long)st.st_size;
    }
    if (d) closedir(d);
    return t;
}

int state_save(const pstate_t *s)
{
    char tmp[] = STATE_FILE ".tmp";
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "HBSTATE 1\nqpos=%d\npos_ms=%u\natt=%d\natt_bt=%d\ncap=%d\ntab=%d\nshuffle=%d\nrepeat=%d\nsleep_min=%d\nqn=%d\nsig=%08x\ntheme=%d\nthe=%d\nrg=%d\neq_on=%d\neq_pre=%d\neq_c=%d,%d,%d,%d,%d,%d\neq_magic=%d\neqm=%d,%d\ntz=%d\nntp_auto=%d\nwf_slp=%d\nbt_low=%d\nwg=%d\nbtcodec=%d\nresume=%d\nrq=%d\nnbuf=%d\ncovmax=%d\ndfilter=%d\naoff=%d\ngain=%d\nrhide=%d\nlang=%d\nsv_mode=%d\nsv_min=%d\nsv_file=%s\ndldir=%s\nbl=%d\nt_known=%ld\ncur=%s\n",
            s->qpos, s->pos_ms, s->att, s->att_bt, s->cap, s->tab, s->shuffle, s->repeat, s->sleep_min, s->qn, s->sig, s->theme, s->skip_the, s->rg_mode, s->eq_on, s->eq_pre,
            s->eq_c[0], s->eq_c[1], s->eq_c[2], s->eq_c[3], s->eq_c[4], s->eq_c[5], s->eq_magic, s->eqm_on, s->eqm_pre, s->tz, s->ntp_auto, s->wf_slp, s->bt_low, s->wg, s->btcodec, s->resume, s->rq, s->nbuf, s->covmax, s->dfilter, s->aoff, s->gain, s->rhide, s->lang, s->sv_mode, s->sv_min, s->sv_file, s->dldir, s->bl, s->t_known, s->cur);
    fflush(f);
    fsync(fileno(f));
    int e = ferror(f);
    fclose(f);
    if (e || rename(tmp, STATE_FILE)) { unlink(tmp); return -1; }
    return 0;
}

int state_load(pstate_t *s)
{
    memset(s, 0, sizeof *s);
    s->aoff = -1; s->cap = -1; s->att = -1; s->att_bt = -1; s->ntp_auto = 1; s->bl = -1; s->resume = 1; s->nbuf = 4; s->covmax = 5; s->dfilter = 1; s->theme = HB_DEFAULT; s->lang = LANG_DEFAULT; s->sv_min = 5; snprintf(s->dldir, sizeof s->dldir, "Jamendo");
    FILE *f = fopen(STATE_FILE, "r");
    if (!f) return -1;
    char l[600];
    if (!fgets(l, sizeof l, f) || strncmp(l, "HBSTATE 1", 9)) { fclose(f); return -1; }
    while (fgets(l, sizeof l, f)) {
        char *e = strchr(l, '\n');
        if (e) *e = 0;
        char *v = strchr(l, '=');
        if (!v) continue;
        *v++ = 0;
        if (!strcmp(l, "qpos")) s->qpos = atoi(v);
        else if (!strcmp(l, "pos_ms")) s->pos_ms = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(l, "att")) s->att = atoi(v);
        else if (!strcmp(l, "att_bt")) s->att_bt = atoi(v);
        else if (!strcmp(l, "cap")) s->cap = atoi(v);
        else if (!strcmp(l, "tab")) s->tab = atoi(v);
        else if (!strcmp(l, "shuffle")) s->shuffle = atoi(v);
        else if (!strcmp(l, "repeat")) s->repeat = atoi(v);
        else if (!strcmp(l, "sleep_min")) s->sleep_min = atoi(v);
        else if (!strcmp(l, "qn")) s->qn = atoi(v);
        else if (!strcmp(l, "sig")) s->sig = (uint32_t)strtoul(v, NULL, 16);
        else if (!strcmp(l, "theme")) s->theme = atoi(v);
        else if (!strcmp(l, "the")) s->skip_the = atoi(v);
        else if (!strcmp(l, "rg")) s->rg_mode = atoi(v);
        else if (!strcmp(l, "eq_on")) s->eq_on = atoi(v);
        else if (!strcmp(l, "eq_pre")) s->eq_pre = atoi(v);
        else if (!strcmp(l, "eq_c")) { for (int i = 0; i < 6 && *v; i++) { s->eq_c[i] = atoi(v); v = strchr(v, ','); if (!v) break; v++; } }
        else if (!strcmp(l, "eq_magic")) s->eq_magic = atoi(v);
        else if (!strcmp(l, "eqm")) { s->eqm_on = atoi(v); const char *q = strchr(v, ','); s->eqm_pre = q ? atoi(q + 1) : 0; }
        else if (!strcmp(l, "tz")) s->tz = atoi(v);
        else if (!strcmp(l, "ntp_auto")) s->ntp_auto = atoi(v);
        else if (!strcmp(l, "wf_slp")) s->wf_slp = atoi(v);
        else if (!strcmp(l, "bt_low")) s->bt_low = atoi(v);
        else if (!strcmp(l, "wg")) s->wg = atoi(v);
        else if (!strcmp(l, "btcodec")) s->btcodec = atoi(v);
        else if (!strcmp(l, "resume")) s->resume = atoi(v);
        else if (!strcmp(l, "rq")) s->rq = atoi(v);
        else if (!strcmp(l, "nbuf")) s->nbuf = atoi(v);
        else if (!strcmp(l, "covmax")) s->covmax = atoi(v);
        else if (!strcmp(l, "dfilter")) s->dfilter = atoi(v);
        else if (!strcmp(l, "aoff")) s->aoff = atoi(v);
        else if (!strcmp(l, "gain")) s->gain = atoi(v);
        else if (!strcmp(l, "rhide")) s->rhide = atoi(v);
        else if (!strcmp(l, "lang")) s->lang = atoi(v);
        else if (!strcmp(l, "sv_mode")) s->sv_mode = atoi(v);
        else if (!strcmp(l, "sv_min")) s->sv_min = atoi(v);
        else if (!strcmp(l, "sv_file")) snprintf(s->sv_file, sizeof s->sv_file, "%s", v);
        else if (!strcmp(l, "dldir")) snprintf(s->dldir, sizeof s->dldir, "%s", v);
        else if (!strcmp(l, "bl")) s->bl = atoi(v);
        else if (!strcmp(l, "t_known")) s->t_known = atol(v);
        else if (!strcmp(l, "cur")) snprintf(s->cur, sizeof s->cur, "%s", v);
    }
    fclose(f);
    s->valid = 1;
    return 0;
}

int queue_save(const int *idx, const int *rank, int n, uint32_t sig)
{
    char tmp[] = QUEUE_FILE ".tmp";
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    uint32_t h[3] = {0x48425131u, sig, (uint32_t)n};
    fwrite(h, sizeof h, 1, f);
    for (int i = 0; i < n; i++) { int p[2] = {idx[i], rank[i]}; fwrite(p, sizeof p, 1, f); }
    fflush(f);
    fsync(fileno(f));
    int e = ferror(f);
    fclose(f);
    if (e || rename(tmp, QUEUE_FILE)) { unlink(tmp); return -1; }
    return 0;
}

int queue_load(int **idx, int **rank, uint32_t *sig)
{
    FILE *f = fopen(QUEUE_FILE, "rb");
    if (!f) return -1;
    uint32_t h[3];
    if (fread(h, sizeof h, 1, f) != 1 || h[0] != 0x48425131u || h[2] > 200000) { fclose(f); return -1; }
    int n = (int)h[2];
    *idx = malloc(sizeof(int) * (n ? n : 1));
    *rank = malloc(sizeof(int) * (n ? n : 1));
    for (int i = 0; i < n; i++) {
        int p[2];
        if (fread(p, sizeof p, 1, f) != 1) { free(*idx); free(*rank); fclose(f); return -1; }
        (*idx)[i] = p[0]; (*rank)[i] = p[1];
    }
    fclose(f);
    *sig = h[1];
    return n;
}

/* ------------------------------------------------------------------------------------------------ memory */
void sys_mem(mem_t *m)
{
    memset(m, 0, sizeof *m);
    long buffers = 0, shmem = 0;
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return;
    char l[96];
    while (fgets(l, sizeof l, f)) {
        if (!strncmp(l, "MemTotal:", 9)) m->total = atol(l + 9);
        else if (!strncmp(l, "MemFree:", 8)) m->free = atol(l + 8);
        else if (!strncmp(l, "Buffers:", 8)) buffers = atol(l + 8);
        else if (!strncmp(l, "Cached:", 7)) m->cached = atol(l + 7);
        else if (!strncmp(l, "Shmem:", 6)) shmem = atol(l + 6);
    }
    fclose(f);
    m->avail = m->free + buffers + m->cached - shmem;
}
int sys_drop_caches(void)
{
    sync();
    int fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
    if (fd < 0) return -1;
    int r = write(fd, "1\n", 2) == 2 ? 0 : -1;
    close(fd);
    return r;
}
