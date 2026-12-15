/* hang.c : voir hang.h */
#define _GNU_SOURCE
#include "hang.h"
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define DIAG "/mnt/sd_0/R3_RESCUE/Diagnostics"
#define HLOG DIAG "/hang.log"
#define LIMIT_S 6                    /* aucun tour depuis 6 s */
#define SIZE_MAX_B 262144
static volatile unsigned n_ui, n_au;
static volatile int au_busy;
static const char *ramlog;
static char w_what[24], w_path[256];  /* lus sans verrou : une fiche de diagnostic peut etre approximative */
static volatile unsigned w_ms;

void hang_ui(void) { n_ui++; }
void hang_audio(int busy) { n_au++; au_busy = busy; }
void hang_note(const char *what, const char *path, unsigned ms)
{
    snprintf(w_what, sizeof w_what, "%s", what);
    if (path) snprintf(w_path, sizeof w_path, "%s", path);
    w_ms = ms;
}
static void cat(FILE *f, const char *p)
{
    char b[400];
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    ssize_t r = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0) close(fd);
    b[r > 0 ? r : 0] = 0;
    b[strcspn(b, "\n")] = 0;
    fprintf(f, " %s", b[0] ? b : "-");
}
/* carte absente ou pretee au PC : le dossier n'existe pas, rien n'est ecrit */
static FILE *hopen(void)
{
    struct stat st;
    if (stat(DIAG, &st) || !S_ISDIR(st.st_mode)) return NULL;
    if (!stat(HLOG, &st) && st.st_size > SIZE_MAX_B) return NULL;
    return fopen(HLOG, "ae");
}
static void report(const char *who, int s)
{
    FILE *f = hopen();
    if (!f) return;
    time_t t = time(NULL);
    struct tm tm;
    char d[32] = "";
    if (localtime_r(&t, &tm)) strftime(d, sizeof d, "%Y-%m-%d %H:%M:%S", &tm);
    fprintf(f, "=== %s : %s immobile depuis %d s\ndernier travail audio : %s %u ms %s\n", d, who, s, w_what, w_ms, w_path);
    DIR *dir = opendir("/proc/self/task");
    struct dirent *e;
    while (dir && (e = readdir(dir))) {
        char p[300];
        if (e->d_name[0] == '.') continue;
        fprintf(f, "fil %s :", e->d_name);
        snprintf(p, sizeof p, "/proc/self/task/%s/wchan", e->d_name); cat(f, p);
        snprintf(p, sizeof p, "/proc/self/task/%s/stat", e->d_name); cat(f, p);
        fputc('\n', f);
    }
    if (dir) closedir(dir);
    int fd = ramlog ? open(ramlog, O_RDONLY | O_CLOEXEC) : -1;
    if (fd >= 0) {
        char b[1024];
        ssize_t r;
        if (lseek(fd, -4096, SEEK_END) < 0) lseek(fd, 0, SEEK_SET);
        while ((r = read(fd, b, sizeof b)) > 0) fwrite(b, 1, (size_t)r, f);
        close(fd);
    }
    fputc('\n', f);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}
static void back(const char *who, int s)
{
    FILE *f = hopen();
    if (!f) return;
    fprintf(f, "--- %s : reparti apres %d s\n\n", who, s);
    fclose(f);
}
static void *run(void *arg)
{
    (void)arg;
    unsigned lu = n_ui, la = n_au;
    int su = 0, sa = 0;
    for (;;) {
        sleep(1);
        if (n_ui != lu) {
            if (su >= LIMIT_S) back("interface", su);
            lu = n_ui; su = 0;
        } else if (++su == LIMIT_S) report("interface", su);
        if (n_au != la || !au_busy) {
            if (sa >= LIMIT_S) back("audio", sa);
            la = n_au; sa = 0;
        } else if (++sa == LIMIT_S) report("audio", sa);
    }
    return NULL;
}
void hang_init(const char *log)
{
    pthread_t t;
    ramlog = log;
    if (pthread_create(&t, NULL, run, NULL)) return;
    struct sched_param sp = {.sched_priority = 20};      /* au-dessus du moteur audio (10), qui pourrait occuper tout le processeur */
    pthread_setschedparam(t, SCHED_RR, &sp);
    pthread_detach(t);
}
