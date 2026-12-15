/* lyrics.h: lyrics (synchronized LRC or plain text): parsing and line lookup. Pure C, without LVGL or FFmpeg. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define LYR_MAX 65536   /* copied text, final NUL included; beyond: truncated */
#define LYR_MAX_LINES 1000   /* lines kept (one LVGL label each): the first ones of the file, or the first ones by time if synchronized */

typedef struct { uint32_t t_ms; const char *text; } lyr_line_t;   /* t_ms = 0 for lyrics that are not synchronized */
typedef struct { int synced; int n; lyr_line_t *lines; char *buf; } lyr_t;  /* buf owns all the text */

/* 0 = at least one non-empty line; -1 = nothing (out zeroed) */
int  lyr_parse(const char *text, size_t len, lyr_t *out);
/* synchronized: index of the last line with t_ms <= pos_ms, -1 before the first one; not synchronized: -1 */
int  lyr_line_at(const lyr_t *l, uint32_t pos_ms);
/* harmless on a zeroed lyr_t; leaves it zeroed */
void lyr_free(lyr_t *l);

/* lyrics text of the tag of the file (USLT for MP3/WAV, LYRICS/UNSYNCEDLYRICS for FLAC, otherwise FFmpeg), format recognized from the content.
   UTF-8, final NUL, truncated to n-1 bytes; returns the length, 0 = none or unreadable file. */
int  lyr_read_tag(const char *path, char *out, size_t n);
/* lyr_read_tag into an LYR_MAX buffer (heap) then lyr_parse; 0 = ok, -1 = nothing (out zeroed) */
int  lyr_load(const char *path, lyr_t *out);
