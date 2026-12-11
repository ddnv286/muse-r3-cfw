/* i18n.c : recherche dans la table triee. Voir i18n.h. */
#include "i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "i18n_data.h"

const char *const LANG_NAME[LANG_N] = {"English", "Français", "Deutsch", "Español", "Italiano", "Nederlands", "中文", "日本語"};
static int lang = LANG_DEFAULT;

void i18n_set(int l) { lang = l >= 0 && l < LANG_N ? l : LANG_DEFAULT; }
int i18n_lang(void) { return lang; }
char i18n_dec(void) { return lang == LANG_EN || lang >= LANG_ZH ? '.' : ','; }

static int cmp(const void *k, const void *e) { return strcmp(k, ((const i18n_row_t *)e)->k); }
const char *tr(const char *fr)
{
    if (lang == LANG_FR || !fr) return fr;
    const i18n_row_t *r = bsearch(fr, I18N, I18N_N, sizeof I18N[0], cmp);
    if (!r) return fr;
    return r->v[lang > LANG_FR ? lang - 1 : lang];
}
const char *trn(long v, const char *one, const char *many)
{
    int plural = lang == LANG_FR ? v > 1 : v != 1;
    return tr(plural ? many : one);
}
const char *trc(long v, const char *one, const char *many)
{
    static __thread char buf[4][96];
    static __thread unsigned k;
    char *b = buf[k++ & 3];
    snprintf(b, sizeof buf[0], trn(v, one, many), (int)v);
    return b;
}
