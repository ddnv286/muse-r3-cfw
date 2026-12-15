/* json.h: minimal JSON reading, without allocation, for the small answers of the APIs (Radio Browser, Radio Paradise).
 * The texts come from the Internet: everything is bounded, a malformed answer gives NULL or the default value. */
#ifndef JSON_H
#define JSON_H
#include <stddef.h>

const char *js_skip(const char *p);                           /* skips a value; NULL if malformed */
const char *js_find(const char *obj, const char *key);        /* value of a key of the object obj (first level) or NULL */
int  js_str(const char *obj, const char *key, char *out, size_t n);   /* 1: string found, decoded to UTF-8 */
long js_int(const char *obj, const char *key, long def);      /* number, boolean, or number in quotes */
const char *js_first(const char *arr);                        /* first element of an array or NULL */
const char *js_next(const char *elem);                        /* next element or NULL */
#endif
