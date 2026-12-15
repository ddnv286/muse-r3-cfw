/* ui.h : interface LVGL (ecrans navigation + lecture en cours) */
#ifndef UI_H
#define UI_H
#include "lvgl.h"
#include "app.h"

#define SW 360
#define SH 480

void ui_init(const lv_font_t *f13, const lv_font_t *f16, const lv_font_t *f20, const lv_font_t *f24, lib_t *lib, int scan_running, int theme);
void ui_set_lib(lib_t *lib);
void ui_audio_event(void);
void ui_cover_event(void);
void ui_scan_tick(void);
void ui_vol_flash(void);
int  ui_swipe_guard(void);             /* 1 : un glissement vient de changer d'ecran, un nouveau contact est un rebond */
lib_t *ui_lib(void);
void ui_open_np(void);
void ui_close_np(void);
void ui_battery(const bat_t *b);       /* icone barre d'etat + ecran Reglages */
void ui_usb_prompt(int show);          /* invite "Stockage USB ?" */
void ui_usb_mode(int on);              /* ecran "mode stockage" plein ecran */
void ui_toast(const char *msg);
const char *ui_version(void);                      /* « 0.1.0 (006-abc1234, 2026-12-15) » */        /* message bref (2 s) */
int  ui_get_tab(void);
void ui_set_tab(int t);
void ui_settings_open(void);
int  ui_get_theme(void);
void ui_set_theme(int idx);            /* bascule a chaud + memorisation (persist) */
void ui_set_gray(int on);              /* debug : niveaux de gris */
void ui_show_page(const char *name);   /* test : home | lib | np | set | thm */
void ui_search_set(const char *q);     /* test : texte de recherche */
void ui_search_filter(int f);          /* test : puce (0 Tout, 1 Artistes, 2 Albums, 3 Titres, 4 Radios, 5 Jamendo) */
void ui_sheet_close(void);
void ui_power_menu(void);              /* appui long sur Power : Eteindre / Redemarrer / Annuler */
void ui_power_close(void);             /* referme ce menu (ecran eteint), sans toucher aux autres feuilles */
/* economiseur d'ecran (ui_saver.inc) : au lieu d'eteindre l'ecran apres l'inactivite habituelle, l'affiche pendant `min` minutes */
enum { SV_OFF, SV_COVER, SV_IMAGES, SV_N };      /* arret ; pochette, titre et artiste en cours ; images de la carte */
typedef struct { int mode, min; char file[160]; } saver_cfg_t;      /* file : une seule image ; vide : toutes a tour de role */
saver_cfg_t *ui_saver_cfg(void);
int  ui_saver_start(void);     /* 1 : en marche (ou sa premiere image arrive) ; 0 : rien a montrer, eteindre l'ecran */
void ui_saver_arm(void);       /* l'ecran vient de s'eteindre : prepare l'ecran de verrouillage */
int  ui_saver_lock(void);      /* Power rallume : 1 s'il est en place, 0 : montrer l'ecran d'avant */
int  ui_saver_drag(int dx, int dy, int up);      /* doigt pose sur lui ; 1 : glisse vers le haut, il est ferme */
int  ui_saver_stop(void);      /* 1 : il etait a l'ecran, qui revient a ce qu'il montrait avant */
int  ui_saver_on(void);
void ui_wake(void);            /* appele au reveil de l'ecran : redessine tout */

/* Appels de l'UI vers l'application (main.c) */
void app_usb_choice(int mode);         /* 2 = DAC, 1 = Stockage, 0 = Ignorer */
void app_dac_quit(void);               /* quitte le mode DAC (bouton) */
void ui_dac_mode(int on);              /* ecran « mode DAC » plein ecran */
void app_rescan(void);
void app_rescan_quiet(void);
enum { PW_OFF = 1, PW_REBOOT, PW_UPDATE, PW_HIBY };   /* PW_UPDATE : recovery ; PW_HIBY : lecteur d'origine une fois */
void app_power(int mode);            /* 0 = eteindre, 1 = redemarrer : sortie propre puis commande systeme */
int  app_get_resume(void);             /* « Reprendre au demarrage » */
void app_set_resume(int on);
int  app_get_lang(void);               /* langue (i18n.h) */
void app_set_lang(int l);              /* enregistre puis relance l'interface */
/* reglages « En ligne » (main.c) */
int  app_get_rq(void);                       /* qualite des radios : 0 Max, 1 Haute, 2 Economie */
void app_set_rq(int m);
int  app_get_nbuf(void);                     /* tampon reseau, en secondes */
void app_set_nbuf(int s);
int  app_get_covmax(void);                   /* taille maximale du cache de pochettes, en Mo */
void app_set_covmax(int mb);
void app_get_dldir(char *out, size_t n);     /* dossier de telechargement Jamendo, relatif a la carte */
void app_set_dldir(const char *rel);
long app_cache_bytes(void);                  /* pochettes, miniatures et logos en cache : ce que « Vider le cache » efface */
long app_cover_bytes(void);                  /* les seules grandes pochettes, bornees par app_get_covmax() */
void app_cache_clear(void);
int  app_screen_on(void);
int  app_get_auto_off(void);            /* extinction automatique, minutes (0 = jamais) */
void app_set_auto_off(int m);
int  app_get_sleep_min(void);
void app_set_sleep_min(int m);
void app_set_cap(int cap);
const char *app_playlist_dir(void);     /* dossier des playlists M3U (option -P) */
int  app_get_bl(void);                 /* retroeclairage 1..255 */
void app_set_bl(int v);
void ui_net_event(void);               /* l'etat du Wi-Fi ou de l'horloge a change */
void ui_bt_event(void);                /* l'etat du Bluetooth a change */
void app_save_req(void);               /* demande une sauvegarde de l'etat (theme, onglet...) */
#endif
