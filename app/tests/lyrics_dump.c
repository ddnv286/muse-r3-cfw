/* lyrics_dump: host tool. For each file: path, format, bytes of lyrics, synced|static|none, number of lines, first 2 lines (separated by TAB).
   Usage: lyrics_dump <file>...   or   lyrics_dump -   (paths separated by line ends on stdin). Exit 0. */
#include "../lyrics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ffd_lyrics(const char *path, char *out, size_t n)   /* stub: replaces ffdec.c (no FFmpeg on the host) */
{ (void)path; (void)out; (void)n; return 0; }

static const char *sniff(const char *path)
{
    unsigned char h[12] = {0};
    size_t k = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return "ffmpeg";
    k = fread(h, 1, sizeof h, f);
    if (k >= 4 && !memcmp(h, "fLaC", 4)) { fclose(f); return "flac"; }
    if (k >= 10 && !memcmp(h, "ID3", 3)) {
        /* ID3 then fLaC -> flac, otherwise mp3 (same rule as lyrics.c) */
        long sz = ((h[6] & 0x7f) << 21) | ((h[7] & 0x7f) << 14) | ((h[8] & 0x7f) << 7) | (h[9] & 0x7f);
        unsigned char m[4] = {0};
        if (h[5] & 0x10) sz += 10;
        if (!fseek(f, 10 + sz, SEEK_SET) && fread(m, 1, 4, f) == 4 && !memcmp(m, "fLaC", 4)) { fclose(f); return "flac"; }
        fclose(f);
        return "mp3";
    }
    fclose(f);
    if (k >= 3 && !memcmp(h, "ID3", 3)) return "mp3";
    if (k >= 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) return "wav";
    return "ffmpeg";
}

static void put(const char *s)
{
    for (; *s; s++) putchar(*s == '\t' || *s == '\n' || *s == '\r' ? ' ' : *s);
}

static void one(const char *path, char *buf)
{
    const char *fmt = sniff(path);
    int n = lyr_read_tag(path, buf, LYR_MAX);
    lyr_t l = {0};
    int ok = n > 0 && lyr_parse(buf, (size_t)n, &l) == 0;
    put(path);
    printf("\t%s\t%d\t%s\t%d\t", fmt, n > 0 ? n : 0, ok ? (l.synced ? "synced" : "static") : "none", ok ? l.n : 0);
    if (ok && l.n > 0) put(l.lines[0].text);
    putchar('\t');
    if (ok && l.n > 1) put(l.lines[1].text);
    putchar('\n');
    lyr_free(&l);
}

int main(int argc, char **argv)
{
    char *buf = malloc(LYR_MAX);
    if (!buf) return 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-")) {
            char *ln = NULL; size_t cap = 0; ssize_t r;
            while ((r = getline(&ln, &cap, stdin)) > 0) {
                while (r > 0 && (ln[r - 1] == '\n' || ln[r - 1] == '\r')) ln[--r] = 0;
                if (r > 0) one(ln, buf);
            }
            free(ln);
        } else one(argv[i], buf);
    }
    free(buf);
    return 0;
}
