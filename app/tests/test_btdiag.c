/* test_btdiag.c: Bluetooth log: masked addresses, queue, file (make test-host) */
#include "btdiag.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("ECHEC %s:%d : %s\n", __FILE__, __LINE__, #c); } } while (0)
static void mask(const char *in, const char *want) { char b[200]; snprintf(b, sizeof b, "%s", in); btdiag_mask(b); CHECK(!strcmp(b, want)); }
static int count(const char *p, const char *what)
{
    static char b[400000];
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    size_t n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    b[n] = 0;
    int k = 0;
    for (char *s = b; (s = strstr(s, what)); s += strlen(what)) k++;
    return k;
}
int main(void)
{
    mask("bt : 01:23:45:67:89:AB ok", "bt : xx:xx:xx:xx:xx:xx ok");
    mask("/org/bluez/1/hci0/dev_01_23_45_67_89_ab", "/org/bluez/1/hci0/dev_xx_xx_xx_xx_xx_xx");
    mask("01:23:45:67:89:AB01:23:45:67:89:AB", "xx:xx:xx:xx:xx:xxxx:xx:xx:xx:xx:xx");
    mask("12:34:56 48000 Hz", "12:34:56 48000 Hz");
    mask("", "");
    CHECK(btdiag_wants("bt : aplay -D %s") && btdiag_wants("sortie Bluetooth ouverte") && !btdiag_wants("batterie %d"));
    CHECK(btdiag_db(0) == -99 && btdiag_db(32767) == 0 && btdiag_db(3277) == -20);
    char d[] = "/tmp/btdiagXXXXXX", p[64], o[80], big[900];
    CHECK(mkdtemp(d) != NULL);
    snprintf(p, sizeof p, "%s/bluetooth.log", d); snprintf(o, sizeof o, "%s.1", p);
    btdiag_add("lost: no folder");
    btdiag_flush("/nonexistent/folder", 0);
    btdiag_flush(d, 0);
    CHECK(access(p, F_OK));                                  /* nothing to write: no file */
    btdiag_add("error 01:23:45:67:89:AB\nsecond line");
    memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0;
    btdiag_add(big);
    btdiag_flush(d, 1700000000);
    CHECK(count(p, "\n") == 2 && count(p, "01:23") == 0 && count(p, "xx:xx second line") == 1);
    for (int i = 0; i < 108; i++) btdiag_add("x");
    btdiag_flush(d, 1700000000);
    CHECK(count(p, "| x\n") == 96 && count(p, "12 lines lost") == 1);
    for (int i = 0; i < 700; i++) { btdiag_add(big); btdiag_flush(d, 1700000000); }
    struct stat st;
    CHECK(!stat(o, &st) && !stat(p, &st) && st.st_size < 270000);       /* rotation */
    unlink(p); unlink(o); rmdir(d);
    printf("test_btdiag : %d controles, %d echec(s)\n", checks, fails);
    return fails != 0;
}
