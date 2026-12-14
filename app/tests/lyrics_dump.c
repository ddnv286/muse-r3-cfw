/* lyrics_dump : outil hote. Pour chaque fichier : chemin, format, octets de paroles, synced|static|none, nb lignes, 2 premieres lignes (separes par TAB).
   Usage : lyrics_dump <fichier>...   ou   lyrics_dump -   (chemins separes par des retours a la ligne sur stdin). Sortie 0. */
#include "../lyrics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ffd_lyrics(const char *path, char *out, size_t n)   /* bouchon : remplace ffdec.c (FFmpeg absent sur l'hote) */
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
        /* ID3 puis fLaC -> flac, sinon mp3 (meme regle que lyrics.c) */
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
