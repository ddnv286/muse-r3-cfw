/* tagutil.h: low-level reading of the tags (shared by lib.c / lyrics.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

uint32_t tu_be32(const uint8_t *p);
uint32_t tu_le32(const uint8_t *p);
uint32_t tu_synchsafe(const uint8_t *p);
int      tu_pread_all(int fd, void *b, size_t n, off_t off);            /* 0 = all n bytes read */
void     tu_put_utf8(char *d, size_t n, size_t *o, unsigned c);          /* appends c in UTF-8 if there is room (final NUL reserved) */
void     tu_id3_text(const uint8_t *b, size_t n, char *dst, size_t dn);  /* encoding byte + data -> UTF-8, final NUL */
