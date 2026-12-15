/* fwupd.h: check of an r3.upt before handing it to the recovery (the only one that writes to flash). */
#ifndef FWUPD_H
#define FWUPD_H
#include <stddef.h>

enum { FW_OK = 0, FW_NOFILE = -1, FW_BAD = -2, FW_MODEL = -3, FW_SUM = -4 };

/* complete ISO, VERSION.TXT of this model, and MD5 of each part listed in UPDATE.TXT. ver: version date. */
int fw_verify(const char *path, char *ver, size_t cap);
int fw_start(const char *path);                         /* same thing in a thread; -1 if already running */
int fw_done(int *res, char *ver, size_t cap);           /* 1 only once, when the thread has finished */
void md5_string(const char *s, char out[33]);           /* MD5 of a text, in hexadecimal (Subsonic token) */
#endif
