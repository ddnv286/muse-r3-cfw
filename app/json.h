/* json.h : lecture JSON minimale, sans allocation, pour les petites reponses des API (Radio Browser, Radio Paradise).
 * Les textes viennent d'Internet : tout est borne, une reponse mal formee donne NULL ou la valeur par defaut. */
#ifndef JSON_H
#define JSON_H
#include <stddef.h>

const char *js_skip(const char *p);                           /* saute une valeur ; NULL si mal formee */
const char *js_find(const char *obj, const char *key);        /* valeur d'une cle de l'objet obj (premier niveau) ou NULL */
int  js_str(const char *obj, const char *key, char *out, size_t n);   /* 1 : chaine trouvee, decodee en UTF-8 */
long js_int(const char *obj, const char *key, long def);      /* nombre, booleen, ou nombre entre guillemets */
const char *js_first(const char *arr);                        /* premier element d'un tableau ou NULL */
const char *js_next(const char *elem);                        /* element suivant ou NULL */
#endif
