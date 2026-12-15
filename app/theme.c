/* theme.c: one table of tokens per theme (themes.h, generated and checked by design/tools/themes.py),
 * one shared lv_style_t per role. Live switch = rewriting the colours in these styles + report_style_change. */
#include "theme.h"
#include "app.h"
#include <string.h>

#define USER_FILE DATA_DIR "/themes"
static lv_style_t sf[F_N], st[T_N];
static int cur_idx, gray, inited;
static thuser_t user[TH_USER_MAX];
static hb_theme_t user_th[TH_USER_MAX];                 /* the same ones in the form of the built-in themes */
static int nuser;

static void users_refresh(void) { for (int k = 0; k < nuser; k++) tu_to_theme(&user[k], &user_th[k]); }
int theme_count(void) { return HB_NTHEMES + nuser; }
const hb_theme_t *theme_get(int idx)
{
    if (idx < 0 || idx >= theme_count()) idx = HB_DEFAULT;
    return idx < HB_NTHEMES ? &HB_THEMES[idx] : &user_th[idx - HB_NTHEMES];
}
static uint32_t grey_rgb(uint32_t c)                    /* debug mode: approximate grey (the built-in themes have their exact table) */
{
    uint32_t g = ((c >> 16 & 255) * 54 + (c >> 8 & 255) * 183 + (c & 255) * 19) >> 8;
    return g << 16 | g << 8 | g;
}
const hb_theme_t *theme_cur(void)
{
    if (!gray) return theme_get(cur_idx);
    if (cur_idx < HB_NTHEMES) return &HB_THEMES_GRAY[cur_idx];
    static hb_theme_t g;
    g = *theme_get(cur_idx);
    uint32_t *c[] = {&g.bg, &g.surface, &g.surface_hi, &g.text, &g.text2, &g.accent, &g.accent_pressed, &g.sep, &g.error, &g.on_accent, &g.fill, &g.fill_pressed};
    for (int i = 0; i < 12; i++) *c[i] = grey_rgb(*c[i]);
    return &g;
}
int theme_index(void) { return cur_idx; }
int theme_persist_id(void) { return cur_idx < HB_NTHEMES ? cur_idx : 100 + cur_idx - HB_NTHEMES; }
int theme_is_gray(void) { return gray; }

static void load(void)
{
    const hb_theme_t *t = theme_cur();
    const uint32_t fill[F_N] = {t->bg, t->surface, t->surface_hi, t->fill, t->fill_pressed, t->sep, t->error, t->text, t->text2};
    const uint32_t txt[T_N] = {t->text, t->text2, t->accent, t->on_accent, t->error};
    for (int i = 0; i < F_N; i++) lv_style_set_bg_color(&sf[i], lv_color_hex(fill[i]));
    for (int i = 0; i < T_N; i++) { lv_style_set_text_color(&st[i], lv_color_hex(txt[i])); lv_style_set_line_color(&st[i], lv_color_hex(txt[i])); }
}

void theme_init(int id)
{
    nuser = tu_load(USER_FILE, user, TH_USER_MAX);
    users_refresh();
    cur_idx = id >= 100 ? (id - 100 < nuser ? HB_NTHEMES + id - 100 : HB_DEFAULT) : id >= 0 && id < HB_NTHEMES ? id : HB_DEFAULT;
    if (!inited) {
        for (int i = 0; i < F_N; i++) { lv_style_init(&sf[i]); lv_style_set_bg_opa(&sf[i], LV_OPA_COVER); }
        for (int i = 0; i < T_N; i++) lv_style_init(&st[i]);
        inited = 1;
    }
    load();
}

static void reload(void)
{
    load();
    for (int i = 0; i < F_N; i++) lv_obj_report_style_change(&sf[i]);
    for (int i = 0; i < T_N; i++) lv_obj_report_style_change(&st[i]);
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}
void theme_set(int idx) { if (idx < 0 || idx >= theme_count()) return; cur_idx = idx; reload(); }
int theme_user_store(int k, const thuser_t *t)
{
    if (k < 0 && nuser >= TH_USER_MAX) return -1;
    thuser_t old[TH_USER_MAX];
    int on = nuser;
    memcpy(old, user, sizeof user);
    if (k < 0 || k >= nuser) k = nuser++;
    user[k] = *t;
    if (tu_save(USER_FILE, user, nuser)) { memcpy(user, old, sizeof user); nuser = on; return -1; }
    users_refresh();
    return k;
}
void theme_user_remove(int k)
{
    if (k < 0 || k >= nuser) return;
    int gone = HB_NTHEMES + k;
    memmove(&user[k], &user[k + 1], sizeof user[0] * (size_t)(nuser - k - 1));
    nuser--;
    tu_save(USER_FILE, user, nuser);
    users_refresh();
    if (cur_idx == gone) cur_idx = HB_DEFAULT; else if (cur_idx > gone) cur_idx--;
    reload();
}
void theme_set_gray(int on) { gray = on ? 1 : 0; reload(); }

void theme_fill(lv_obj_t *o, int role, lv_style_selector_t sel)
{
    for (int i = 0; i < F_N; i++) lv_obj_remove_style(o, &sf[i], sel);
    lv_obj_add_style(o, &sf[role], sel);
}
void theme_unfill(lv_obj_t *o, lv_style_selector_t sel)
{
    for (int i = 0; i < F_N; i++) lv_obj_remove_style(o, &sf[i], sel);
}
void theme_text(lv_obj_t *o, int role)
{
    for (int i = 0; i < T_N; i++) lv_obj_remove_style(o, &st[i], 0);
    lv_obj_add_style(o, &st[role], 0);
}
void theme_pressed(lv_obj_t *o, int role) { lv_obj_add_style(o, &sf[role], LV_STATE_PRESSED); }
