/* fwupd.h : verification d'un r3.upt avant de le confier au recovery (qui seul ecrit en flash). */
#ifndef FWUPD_H
#define FWUPD_H
#include <stddef.h>

enum { FW_OK = 0, FW_NOFILE = -1, FW_BAD = -2, FW_MODEL = -3, FW_SUM = -4 };

/* ISO complete, VERSION.TXT de ce modele, et MD5 de chaque partie listee dans UPDATE.TXT. ver : date de version. */
int fw_verify(const char *path, char *ver, size_t cap);
int fw_start(const char *path);                         /* meme chose dans un fil ; -1 si deja en cours */
int fw_done(int *res, char *ver, size_t cap);           /* 1 une seule fois, quand le fil a fini */
void md5_string(const char *s, char out[33]);           /* MD5 d'un texte, en hexadecimal (jeton Subsonic) */
#endif
