/* i18n.h : traductions. Le texte francais du code sert de cle ; la table (i18n/strings.txt -> i18n_data.h, tools/gen_i18n.py)
 * donne les autres langues. Un texte absent de la table reste en francais. Les noms (titres, artistes, stations) ne passent
 * jamais par tr(). */
#ifndef I18N_H
#define I18N_H
#include <stddef.h>
enum { LANG_EN, LANG_FR, LANG_DE, LANG_ES, LANG_IT, LANG_NL, LANG_ZH, LANG_JA, LANG_N };      /* ordre enregistre dans state */
#define LANG_DEFAULT LANG_EN
extern const char *const LANG_NAME[LANG_N];                    /* chaque langue dans sa langue */

void i18n_set(int lang);                                        /* au demarrage seulement : les vues sont construites ensuite */
int  i18n_lang(void);
char i18n_dec(void);                                            /* separateur decimal : « , » ou « . » */
const char *tr(const char *fr) __attribute__((format_arg(1)));
/* gabarit au singulier ou au pluriel selon v, traduit */
const char *trn(long v, const char *one, const char *many) __attribute__((format_arg(2)));
/* « 3 titres » : rend un des quatre tampons du fil appelant (quatre au plus dans un meme appel) */
const char *trc(long v, const char *one, const char *many);
#define N_(s) s                                                 /* texte d'un tableau, traduit a l'usage par tr() */
#endif
