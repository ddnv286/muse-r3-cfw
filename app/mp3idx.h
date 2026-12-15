/* mp3idx.h: byte position of an MP3 frame, by reading only the headers. Without a table, dr_mp3 decodes everything from the
 * start at each seek (several tens of seconds on the R3). A single thread (audio): the last file stays in memory. */
#ifndef MP3IDX_H
#define MP3IDX_H
#include <stdint.h>
#define MP3IDX_LEAD 16               /* frames decoded before the target: fills the bit reservoir (like dr_mp3) */
/* start: byte of the first audio frame; pcm: wanted PCM frame, encoder delay included.
 * 0: *byte = byte of frame *first, *frame = frame that contains pcm (first <= frame), *spf = PCM frames per MP3 frame.
 * -1: irregular stream or end of file reached before the target -> the caller keeps the slow method. */
int mp3idx_find(const char *path, uint64_t start, uint64_t pcm, uint64_t *byte, uint64_t *first, uint64_t *frame, unsigned *spf);
void mp3idx_drop(void);
#endif
