/* keyheld <code> [fenetre_ms] : sortie 0 si la touche evdev <code> est enfoncee a un instant de la fenetre, 1 sinon, 2 erreur.
 * Interroge EVIOCGKEY sur /dev/input/event0..9 (aucune ecriture). KEY_PREVIOUSSONG = 165. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <time.h>
static int held(const int *fds, int n, int code)
{
    for (int i = 0; i < n; i++) {
        unsigned long bits[KEY_MAX / (8 * sizeof(long)) + 1];
        memset(bits, 0, sizeof bits);
        if (ioctl(fds[i], EVIOCGKEY(sizeof bits), bits) < 0) continue;
        if (bits[code / (8 * sizeof(long))] & (1UL << (code % (8 * sizeof(long))))) return 1;
    }
    return 0;
}
int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    int code = atoi(argv[1]), win = argc > 2 ? atoi(argv[2]) : 0, fds[10], n = 0;
    if (code < 0 || code >= KEY_MAX) return 2;
    for (int i = 0; i < 10; i++) {
        char p[32];
        snprintf(p, sizeof p, "/dev/input/event%d", i);
        int f = open(p, O_RDONLY | O_NONBLOCK);
        if (f >= 0) fds[n++] = f;
    }
    if (!n) return 2;
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        if (held(fds, n, code)) return 0;
        clock_gettime(CLOCK_MONOTONIC, &t);
        if ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000 >= win) return 1;
        usleep(30000);
    }
}
