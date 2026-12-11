/* btlow.c : copie modifiee du module ALSA Bluetooth d'origine : option « debit reduit » (RAPPORT §33.8) et choix du codec (§37).
 * L'encodeur AAC est dans le module ALSA d'origine, qui prend le debit negocie avec le casque (environ 300 kbit/s).
 * On en fait une copie dans /tmp ; /usr et /etc ne sont jamais modifies.
 *  - debit reduit : 3 instructions changees dans aac_start_encode ;
 *  - choix du codec : le module lit « DefaultCodec= » dans /etc/bluetooth/audio.conf (chaine a 0xcec9c, verifie a l'essai : un seul
 *    open() de ce fichier a l'ouverture) ; la copie lit /tmp/hibyui_home/bt.conf a la place, que l'application ecrit.
 * Si le module n'est pas exactement celui attendu (autre firmware), on ne fait rien. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "btlow.h"

#define SRC_SIZE 1074008                        /* module du firmware 3.7 */
static const struct { long off; uint32_t was, now; } patch[] = {
    {0x1fd94, 0x8e060008, 0x3c060003},          /* debit :          lw a2,8(s0)  -> lui a2,3     (196608 bit/s) */
    {0x1fe40, 0x8e020018, 0x00001021},          /* debit variable : lw v0,24(s0) -> move v0,zero (constant) */
    {0x1ffb8, 0x8e06000c, 0x3c060003},          /* debit de pointe : lw a2,12(s0) -> lui a2,3 */
};
#define NPATCH ((int)(sizeof patch / sizeof patch[0]))
#define CONF_OFF 0xcec9c
static const char conf_was[26] = BTMOD_CONF_ORIG;                /* avec son octet nul */
static const char conf_now[26] = BTMOD_CONF;                      /* 24 caracteres + 2 octets nuls */

/* 1 si le fichier a la bonne taille et les mots attendus (d'origine ou modifies) ; low : debit, conf : chemin du fichier de configuration */
static int matches(const char *path, int low, int conf)
{
    struct stat st;
    if (stat(path, &st) || st.st_size != SRC_SIZE) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int ok = 1;
    for (int i = 0; i < NPATCH && ok; i++) {
        uint32_t w = 0;
        ok = !fseek(f, patch[i].off, SEEK_SET) && fread(&w, 4, 1, f) == 1 && w == (low ? patch[i].now : patch[i].was);
    }
    char c[sizeof conf_was];
    if (ok) ok = !fseek(f, CONF_OFF, SEEK_SET) && fread(c, sizeof c, 1, f) == 1 && !memcmp(c, conf ? conf_now : conf_was, sizeof c);
    fclose(f);
    return ok;
}

int btlow_available(const char *src) { return matches(src, 0, 0); }

/* nom de la copie pour cette combinaison */
void btmod_path(int low, int conf, char *out, size_t n)
{
    snprintf(out, n, "/tmp/hibyui_home/libasound_module_pcm_bluetooth_%s%s.so", low ? "low" : "std", conf ? "_c" : "");
}

/* cree (ou reutilise) la copie modifiee ; 0 si elle est prete. Les autres copies de /tmp sont retirees (1 Mo de memoire chacune). */
int btmod_make(const char *src, const char *dst, int low, int conf)
{
    if (matches(dst, low, conf)) return 0;
    if (!matches(src, 0, 0)) return -1;
    char tmp[256];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", dst) >= (int)sizeof tmp) return -1;
    for (int l = 0; l < 2; l++) for (int c = 0; c < 2; c++) {
        char o[256];
        btmod_path(l, c, o, sizeof o);
        if (strcmp(o, dst)) unlink(o);
    }
    FILE *in = fopen(src, "rb"), *out = in ? fopen(tmp, "wb") : NULL;
    int ok = out != NULL;
    static char buf[32768];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    for (int i = 0; low && i < NPATCH && ok; i++) ok = !fseek(out, patch[i].off, SEEK_SET) && fwrite(&patch[i].now, 4, 1, out) == 1;
    if (conf && ok) ok = !fseek(out, CONF_OFF, SEEK_SET) && fwrite(conf_now, sizeof conf_now, 1, out) == 1;
    if (in) fclose(in);
    if (out && fclose(out)) ok = 0;
    if (ok && matches(tmp, low, conf) && !rename(tmp, dst)) return 0;
    unlink(tmp);
    return -1;
}
