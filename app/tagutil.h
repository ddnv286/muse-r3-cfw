/* tagutil.h : lecture bas niveau des etiquettes (partage lib.c / lyrics.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

uint32_t tu_be32(const uint8_t *p);
uint32_t tu_le32(const uint8_t *p);
uint32_t tu_synchsafe(const uint8_t *p);
int      tu_pread_all(int fd, void *b, size_t n, off_t off);            /* 0 = les n octets lus */
void     tu_put_utf8(char *d, size_t n, size_t *o, unsigned c);          /* ajoute c en UTF-8 si de la place reste (NUL final reserve) */
void     tu_id3_text(const uint8_t *b, size_t n, char *dst, size_t dn);  /* octet d'encodage + donnees -> UTF-8, NUL final */
