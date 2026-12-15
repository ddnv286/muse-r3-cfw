/* browse.h: Radio Browser directory (https://api.radio-browser.info), queried in the background. */
#ifndef BROWSE_H
#define BROWSE_H

#define RB_MAX 60                           /* stations by search */
typedef struct { char uuid[40], name[80], url[300], codec[8], cc[3]; int bitrate; } rbst_t;
enum { RB_IDLE, RB_BUSY, RB_OK, RB_OFFLINE, RB_ERR };

/* tag and country may be empty; most listened first. Cancels the previous search. */
void rb_search(const char *tag, const char *cc, int lossless, int min_kbps);
/* search by name (RB_FIND_MAX at most, most listened first); returns a token: rb_token() returns it as long as the results
 * are its own (another search replaces them). Cancels the previous one. */
#define RB_FIND_MAX 20
unsigned rb_find(const char *name);
unsigned rb_token(void);
void rb_cancel(void);                       /* forgets the search and frees the results */
int  rb_state(void);
int  rb_count(void);
int  rb_get(int i, rbst_t *out);            /* 1 if i exists */
unsigned rb_rev(void);                      /* increases at each state change */
void rb_click(const char *uuid);            /* reports a listening, as the directory asks */
#endif
