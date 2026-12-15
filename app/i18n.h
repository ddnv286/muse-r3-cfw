/* i18n.h: translations. The French text of the code is the key; the table (i18n/strings.txt -> i18n_data.h, tools/gen_i18n.py)
 * gives the other languages. A text missing from the table stays in French. Names (titles, artists, stations) never go
 * through tr(). */
#ifndef I18N_H
#define I18N_H
#include <stddef.h>
enum { LANG_EN, LANG_FR, LANG_DE, LANG_ES, LANG_IT, LANG_NL, LANG_ZH, LANG_JA, LANG_N };      /* order saved in state */
#define LANG_DEFAULT LANG_EN
extern const char *const LANG_NAME[LANG_N];                    /* each language in its own language */

void i18n_set(int lang);                                        /* at startup only: the views are built afterwards */
int  i18n_lang(void);
char i18n_dec(void);                                            /* decimal separator: "," or "." */
const char *tr(const char *fr) __attribute__((format_arg(1)));
/* singular or plural template depending on v, translated */
const char *trn(long v, const char *one, const char *many) __attribute__((format_arg(2)));
/* "3 tracks": returns one of the four buffers of the calling thread (four at most in a single call) */
const char *trc(long v, const char *one, const char *many);
#define N_(s) s                                                 /* text of a table, translated when used by tr() */
#endif
