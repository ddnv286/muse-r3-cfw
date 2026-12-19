/* btfreq.c: see btfreq.h */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "btfreq.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/filter.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>
#include "app.h"

#define BTD_PATH "/usr/sbin/bluetoothd"
#define BTD_SIZE 1018052                         /* firmware 3.7 */
/* position in the file = position from the start of the program.
 * Rates: instructions that fill in the capabilities of the player.
 * Labels: bluetoothd numbers its AVCTP commands with one counter that runs to 255, when the packet only holds 4 bits: from the 17th
 * command the answers are not recognized any more, and it stops asking the headset for its volume. A volume key takes two numbers, the next
 * request one: 7 presses after a start, then one per connection. Now: keys 0 to 7, requests 8 + type of command: 11 for "tell me when your
 * volume changes", which waits for a long time, 8 for "set your volume". With the same number, the answer to one would be taken for the other.
 * Table: Control.SetProperties (absolute volume) is declared a{sv} but reads s + v; its arguments now point to the next description, s + v. */
static const struct { uint32_t off, was, now, ptr; } patch[] = {            /* ptr: an address, counted from the start of the program */
    {0x288f4, 0xa3a20023, 0xa3a30023, 0},        /* aac_getcap_ind: rates 8 to 44.1 kHz (0xff) -> 44.1 kHz only (v1 = 1) */
    {0x288f8, 0x240204fc, 0x2402040c, 0},        /* aac_getcap_ind: rates 48 to 96 kHz -> none, channels unchanged */
    {0x2811c, 0x2402fcff, 0x2402fc2f, 0},        /* sbc_getcap_ind: 16 to 48 kHz -> 44.1 kHz only, channel modes unchanged */
    {0x1d710, 0x7c433904, 0x7c433104, 0},        /* avctp_send_passthrough, key pressed: label on 3 bits instead of 4 */
    {0x1d79c, 0x7c433904, 0x7c433104, 0},        /* same, key released */
    {0x1d87c, 0x8f908028, 0x34b00008, 0},        /* avctp_send_vendordep_req: s0 = type | 8 (3: event, 0: command), instead of the page of the counter */
    {0x1d88c, 0x9205e738, 0x02002821, 0},        /* same, label sent = s0 */
    {0x1d8d4, 0x9203e738, 0x02001821, 0},        /* same, label expected in the answer = s0 */
    {0x1d904, 0x9202e738, 0x00000000, 0},        /* same, counter no longer read... */
    {0x1d90c, 0xa202e738, 0x00000000, 0},        /* ...nor written: its address was in s0 */
    {0xc8320, 0x000c9780, 0x000c9790, 1},        /* table of org.bluez.Control, arguments of SetProperties */
};
#define NP ((int)(sizeof patch / sizeof patch[0]))

int btfreq_apply(int fd, uint64_t base)
{
    int todo[NP], n = 0;
#define WAS(i) (patch[i].was + (patch[i].ptr ? (uint32_t)base : 0))
#define NOW(i) (patch[i].now + (patch[i].ptr ? (uint32_t)base : 0))
    for (int i = 0; i < NP; i++) {               /* everything is checked before anything is written */
        uint32_t w = 0;
        if (pread(fd, &w, 4, (off_t)(base + patch[i].off)) != 4) return BTF_FAIL;
        if (w == WAS(i)) todo[n++] = i;
        else if (w != NOW(i)) {
            if (!patch[i].ptr) return BTF_OTHER;
            L("bt : absolute volume not available (%08x)", w);              /* the rest does not depend on it */
        }
    }
    for (int k = 0; k < n; k++) {
        const int i = todo[k];
        uint32_t w = NOW(i);
        if (pwrite(fd, &w, 4, (off_t)(base + patch[i].off)) != 4 ||
            pread(fd, &w, 4, (off_t)(base + patch[i].off)) != 4 || w != NOW(i)) {
            for (; k >= 0; k--) { w = WAS(todo[k]); if (pwrite(fd, &w, 4, (off_t)(base + patch[todo[k]].off)) != 4) break; }
            return BTF_FAIL;
        }
    }
    return 0;
}
int btfreq_base(const char *m, uint64_t *base)
{
    while (*m) {
        const char *e = strchrnul(m, '\n');
        unsigned long long a, b, off;
        char perm[8], path[128] = "";
        if (sscanf(m, "%llx-%llx %7s %llx %*s %*s %127[^\n]", &a, &b, perm, &off, path) == 5 &&
            !off && strchr(perm, 'x') && !strcmp(path, BTD_PATH)) { *base = a; return 0; }
        m = *e ? e + 1 : e;
    }
    return -1;
}
static int slurp(const char *p, char *b, size_t cap)
{
    int fd = open(p, O_RDONLY | O_CLOEXEC), n = 0;
    if (fd < 0) return -1;
    for (ssize_t r; n < (int)cap - 1 && (r = read(fd, b + n, cap - 1 - n)) > 0;) n += (int)r;
    close(fd);
    b[n] = 0;
    return n;
}
int btfreq_fix(void)
{
    struct stat st;
    if (stat(BTD_PATH, &st)) return BTF_NONE;
    if (st.st_size != BTD_SIZE) return BTF_OTHER;
    DIR *d = opendir("/proc");
    if (!d) return BTF_NONE;
    int r = BTF_NONE;
    for (struct dirent *e; r == BTF_NONE && (e = readdir(d));) {
        char p[64], b[16384];
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        int pid = atoi(e->d_name);
        snprintf(p, sizeof p, "/proc/%d/comm", pid);
        if (slurp(p, b, 64) <= 0 || strcmp(b, "bluetoothd\n")) continue;
        snprintf(p, sizeof p, "/proc/%d/maps", pid);
        uint64_t base;
        if (slurp(p, b, sizeof b) <= 0 || btfreq_base(b, &base)) continue;
        snprintf(p, sizeof p, "/proc/%d/mem", pid);
        int fd = open(p, O_RDWR | O_CLOEXEC);
        if (fd < 0) { r = BTF_FAIL; break; }
        r = btfreq_apply(fd, base);
        close(fd);
    }
    closedir(d);
    return r;
}

/* ---- AVDTP: "set configuration" (3) and "reconfigure" (5) commands, sent by whoever opens the stream.
 * HCI packet: 02, 4 bytes ACL, 4 bytes L2CAP, then label + type, command, remote stream, [our stream], services */
int btfreq_parse(const uint8_t *p, size_t n, char *out, size_t cap)
{
    if (n < 12 || p[0] != 2 || (p[9] & 0x0f) || (p[10] != 3 && p[10] != 5)) return 0;
    size_t len = p[5] | p[6] << 8, i = p[10] == 3 ? 13 : 12, end = 9 + len;
    if (end > n) end = n;
    while (i + 2 <= end) {
        unsigned cat = p[i], l = p[i + 1];
        const uint8_t *c = p + i + 2;
        if (!cat || cat > 8 || i + 2 + l > end) return 0;           /* not an AVDTP command */
        if (cat == 7 && l >= 2 && !(c[0] >> 4)) {
            if (c[1] == 0 && l >= 6) {
                unsigned f = c[2] >> 4;
                snprintf(out, cap, "SBC %s Hz bitpool %u-%u", f == 1 ? "48000" : f == 2 ? "44100" : f == 4 ? "32000" : f == 8 ? "16000" : "?", c[4], c[5]);
            } else if (c[1] == 2 && l >= 8) {
                unsigned f = c[3] << 4 | c[4] >> 4;
                unsigned br = (unsigned)(c[5] & 0x7f) << 16 | c[6] << 8 | c[7];
                snprintf(out, cap, "AAC %s Hz %u bit/s max", f == 0x010 ? "44100" : f == 0x008 ? "48000" : "?", br);
            } else snprintf(out, cap, "codec %02x", c[1]);
            return 1;
        }
        i += 2 + l;
    }
    return 0;
}

/* ---- AVRCP: the headset tells its own volume ("volume changed" event, asked by bluetoothd). Answer (stable or changed), 0 to 127; -1: something else.
 * HCI packet: 02, 4 bytes ACL, 4 bytes L2CAP, label, profile 110E, answer, 48 00, company 001958, command 31, 00, length 2, event 0D, volume.
 * Also the answer "accepted" to "set the volume" (command 50, length 1): it holds the level really set. */
int btfreq_level(const uint8_t *p, size_t n)
{
    static const uint8_t s[] = {0x09, 0x48, 0x00, 0x00, 0x19, 0x58, 0x50, 0x00, 0x00, 0x01};
    if (n >= 23 && p[0] == 2 && p[10] == 0x11 && p[11] == 0x0e && !memcmp(p + 12, s, sizeof s)) return p[22] & 0x7f;
    static const uint8_t k[] = {0x48, 0x00, 0x00, 0x19, 0x58, 0x31, 0x00, 0x00, 0x02, 0x0d};
    if (n < 24 || p[0] != 2 || p[10] != 0x11 || p[11] != 0x0e || (p[12] != 0x0d && p[12] != 0x0f) || memcmp(p + 13, k, sizeof k)) return -1;
    return p[23] & 0x7f;
}
/* ---- AVRCP, for the Bluetooth log: buttons of the headset, answers to the buttons in both directions (not the releases, they filled the
 * log), and the events each side asks to be told (01: playback state). No track title: only the codes are read. Same layout as above; a button has 7C, its code (bit 7: released) and 0 after the profile. */
static const char *key_name(unsigned k, char *b, size_t cap)
{
    switch (k) {
    case 0x41: return "volume +";
    case 0x42: return "volume -";
    case 0x44: return "play";
    case 0x45: return "stop";
    case 0x46: return "pause";
    case 0x48: return "rewind";
    case 0x49: return "fast forward";
    case 0x4b: return "next";
    case 0x4c: return "previous";
    }
    snprintf(b, cap, "button %02x", k);
    return b;
}
int btfreq_avrcp(const uint8_t *p, size_t n, int in, char *out, size_t cap)
{
    const char *who = in ? "headset" : "player";
    if (n < 16 || p[0] != 2 || p[10] != 0x11 || p[11] != 0x0e) return 0;
    unsigned type = p[12];
    if (p[14] == 0x7c) {
        if (p[15] & 0x80 || (!in && !type)) return 0;
        char b[16];
        const char *a = type == 0 ? "" : type == 8 ? ", not implemented" : type == 9 ? ", accepted" : type == 10 ? ", rejected" : ", other answer";
        snprintf(out, cap, "%s: %s pressed%s", who, key_name(p[15] & 0x7f, b, sizeof b), a);
        return 1;
    }
    if (!p[14] && n >= 23 && p[18] == 0x50 && in) {
        if (type == 9) snprintf(out, cap, "%s: volume set to %d", who, p[22] & 0x7f);
        else snprintf(out, cap, "%s: set volume %s", who, type == 8 ? "not implemented" : "refused");
        return 1;
    }
    if (p[14] || n < 23 || p[18] != 0x31) return 0;
    if (type == 8 || type == 10) { snprintf(out, cap, "%s: event refused", who); return 1; }
    if (type == 3) { snprintf(out, cap, "%s: asks for event %02x", who, p[22]); return 1; }
    if ((type != 13 && type != 15) || p[22] == 0x0d || n < 24) return 0;
    snprintf(out, cap, "%s: event %02x %s %02x", who, p[22], type == 15 ? "is" : "becomes", p[23]);
    return 1;
}
static int level = -1, level_new;
int btfreq_volume(void) { return level; }
int btfreq_volume_new(void) { int r = level_new; level_new = 0; return r; }
/* a key changed nothing although the headset had time to answer, near the end of the scale: some headsets stop before 127 */
int btfreq_volume_end(int v, int up, int last_v, int last_up, unsigned ms)
{
    if (v < 0) return 0;
    if (v == (up ? 127 : 0)) return 1;
    return v == last_v && up == last_up && ms >= 400 && (up ? v >= 112 : v <= 15);
}
void btfreq_volume_forget(void) { level = -1; level_new = 0; }

int btfreq_filter(int fd)
{
    /* only short packets, stream command 3 or 5 or remote control: the music itself is never copied here */
    struct sock_filter f[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_LEN, 0),
        BPF_JUMP(BPF_JMP | BPF_JGT | BPF_K, 80, 8, 0),
        BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 9),
        BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, 0x0f, 3, 0),
        BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 10),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 3, 3, 0),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 5, 2, 0),
        BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 10),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0x110e, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, 128),
        BPF_STMT(BPF_RET | BPF_K, 0),
    };
    struct sock_fprog fp = {sizeof f / sizeof *f, f};
    return setsockopt(fd, SOL_SOCKET, SO_ATTACH_FILTER, &fp, sizeof fp);
}
static int wfd = -1;
void btfreq_watch(int on)
{
    if (wfd >= 0) { if (on) return; close(wfd); wfd = -1; return; }
    if (!on) return;
    int fd = socket(31 /* AF_BLUETOOTH */, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, 1 /* BTPROTO_HCI */);
    if (fd < 0) return;
    struct { uint32_t type, ev[2]; uint16_t op; } hf = {1u << 2 /* ACL data */, {0, 0}, 0};
    struct { uint16_t family, dev, channel; } a = {31, 0, 0 /* raw */};
    int one = 1;
    if (btfreq_filter(fd) || setsockopt(fd, 0 /* SOL_HCI */, 1 /* HCI_DATA_DIR */, &one, sizeof one) ||
        bind(fd, (struct sockaddr *)&a, sizeof a) || setsockopt(fd, 0, 2 /* HCI_FILTER */, &hf, sizeof hf)) {
        L("bt : connection not watched (%s)", strerror(errno));
        close(fd);
        return;
    }
    wfd = fd;
}
void btfreq_poll(void)
{
    for (int k = 0; wfd >= 0 && k < 8; k++) {
        uint8_t b[128];
        union { struct cmsghdr h; char c[64]; } u;
        char t[80];
        struct iovec v = {b, sizeof b};
        struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = &u, .msg_controllen = sizeof u};
        ssize_t n = recvmsg(wfd, &m, MSG_DONTWAIT);
        if (n < 0) { if (errno != EAGAIN && errno != EINTR) btfreq_watch(0); return; }
        int in = -1;
        for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) if (c->cmsg_level == 0 && c->cmsg_type == 1) memcpy(&in, CMSG_DATA(c), sizeof in);
        int hv = in == 1 ? btfreq_level(b, (size_t)n) : -1;
        if (hv >= 0) {
            if (hv != level) { level = hv; level_new = 1; L("bt : headset volume %d/127", hv); }
        }
        if (in >= 0 && btfreq_avrcp(b, (size_t)n, in, t, sizeof t)) { L("avrcp, %s", t); continue; }
        if (btfreq_parse(b, (size_t)n, t, sizeof t)) L("bt : stream set by the %s: %s", in == 1 ? "headset" : in == 0 ? "player" : "?", t);
    }
}
