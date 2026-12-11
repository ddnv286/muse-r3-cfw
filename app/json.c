/* json.c : voir json.h */
#include "json.h"
#include <stdlib.h>
#include <string.h>

static const char *ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}
static int hex4(const char *p)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        int c = (unsigned char)p[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return -1;
        v = v * 16 + d;
    }
    return v;
}
/* p sur le guillemet ouvrant ; ecrit au plus n octets (caracteres entiers seulement) ; renvoie ce qui suit */
static const char *string(const char *p, char *out, size_t n)
{
    size_t j = 0;
    int full = 0;
    if (*p != '"') return NULL;
    for (p++; *p != '"';) {
        char u[4];
        int len = 1;
        unsigned char c = (unsigned char)*p;
        if (!c) return NULL;
        if (c == '\\') {
            c = (unsigned char)p[1];
            if (!c) return NULL;
            p += 2;
            if (c == 'u') {
                int v = hex4(p);
                if (v < 0) return NULL;
                p += 4;
                unsigned cp = (unsigned)v;
                if (cp >= 0xd800 && cp < 0xdc00 && p[0] == '\\' && p[1] == 'u') {
                    int lo = hex4(p + 2);
                    if (lo >= 0xdc00 && lo < 0xe000) { cp = 0x10000 + ((cp - 0xd800) << 10) + ((unsigned)lo - 0xdc00); p += 6; }
                }
                if (cp >= 0xd800 && cp < 0xe000) cp = '?';
                if (cp < 0x20) u[0] = ' ';
                else if (cp < 0x80) u[0] = (char)cp;
                else if (cp < 0x800) { u[0] = (char)(0xc0 | (cp >> 6)); u[1] = (char)(0x80 | (cp & 63)); len = 2; }
                else if (cp < 0x10000) { u[0] = (char)(0xe0 | (cp >> 12)); u[1] = (char)(0x80 | ((cp >> 6) & 63)); u[2] = (char)(0x80 | (cp & 63)); len = 3; }
                else { u[0] = (char)(0xf0 | (cp >> 18)); u[1] = (char)(0x80 | ((cp >> 12) & 63)); u[2] = (char)(0x80 | ((cp >> 6) & 63)); u[3] = (char)(0x80 | (cp & 63)); len = 4; }
            } else
                u[0] = c == 'n' || c == 'r' || c == 't' || c == 'b' || c == 'f' ? ' ' : (char)c;
        } else {
            len = c < 0xc0 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
            for (int i = 0; i < len; i++) {
                if (!p[i] || (i && ((unsigned char)p[i] & 0xc0) != 0x80)) { len = i ? i : 1; break; }
                u[i] = p[i];
            }
            if (len == 1) u[0] = c < 0x20 ? ' ' : c < 0x80 ? (char)c : '?';
            p += len;
        }
        if (out && !full) {
            if (j + (size_t)len < n) { memcpy(out + j, u, (size_t)len); j += (size_t)len; }
            else full = 1;
        }
    }
    if (out && n) out[j] = 0;
    return p + 1;
}
const char *js_skip(const char *p)
{
    int depth = 0;
    p = ws(p);
    do {
        char c = *p;
        if (!c) return NULL;
        if (c == '"') { if (!(p = string(p, NULL, 0))) return NULL; }
        else if (c == '{' || c == '[') { depth++; p++; }
        else if (c == '}' || c == ']') { if (!depth) return NULL; depth--; p++; }
        else if (c == ',' || c == ':') { if (!depth) return NULL; p++; }
        else { size_t k = strcspn(p, ",:{}[]\" \t\r\n"); if (!k) return NULL; p += k; }
        if (depth) p = ws(p);
    } while (depth);
    return p;
}
const char *js_find(const char *p, const char *key)
{
    p = ws(p);
    if (*p != '{') return NULL;
    p = ws(p + 1);
    while (*p == '"') {
        char k[48];
        const char *v = string(p, k, sizeof k);
        if (!v) return NULL;
        v = ws(v);
        if (*v != ':') return NULL;
        v = ws(v + 1);
        if (!strcmp(k, key)) return v;
        if (!(p = js_skip(v))) return NULL;
        p = ws(p);
        if (*p != ',') return NULL;
        p = ws(p + 1);
    }
    return NULL;
}
int js_str(const char *obj, const char *key, char *out, size_t n)
{
    const char *v = js_find(obj, key);
    if (n) out[0] = 0;
    return v && *v == '"' && string(v, out, n) != NULL;
}
long js_int(const char *obj, const char *key, long def)
{
    const char *v = js_find(obj, key);
    if (!v) return def;
    if (*v == '"') v++;
    if (!strncmp(v, "true", 4)) return 1;
    if (!strncmp(v, "false", 5)) return 0;
    return (*v == '-' || (*v >= '0' && *v <= '9')) ? strtol(v, NULL, 10) : def;
}
const char *js_first(const char *p)
{
    p = ws(p);
    if (*p != '[') return NULL;
    p = ws(p + 1);
    return *p && *p != ']' ? p : NULL;
}
const char *js_next(const char *elem)
{
    const char *p = js_skip(elem);
    if (!p) return NULL;
    p = ws(p);
    if (*p != ',') return NULL;
    p = ws(p + 1);
    return *p && *p != ']' ? p : NULL;
}
