/* btcaps.h : codecs A2DP que le casque connecte accepte, demandes a bluetoothd (socket audio de BlueZ 4, lecture seule).
 * Meme requete que celle du module ALSA a l'ouverture du flux (BT_GET_CAPABILITIES, sans connexion automatique).
 * RAPPORT §37 et §83. Format d'audio/ipc.h de BlueZ 4.101, releve avec un vrai appareil : type = 2 x codec A2DP + 1 (cote
 * recepteur) : 0x01 SBC, 0x03 MPEG-1/2, 0x05 AAC ; le module de HiBy ajoute 0x09 (autres codecs de fabricant), 0x0b aptX et
 * 0x0d LDAC ; « configured » marque le codec de la liaison. */
#ifndef BTCAPS_H
#define BTCAPS_H
#include <stddef.h>
#include <stdint.h>

/* bits renvoyes : 1 << BTC_x (app.h). SBC est obligatoire pour tout casque A2DP. */
#define BTCAPS_OTHER (1u << 8)              /* un codec non reconnu est annonce : ne pas griser aptX ni LDAC */
/* 0 : reponse illisible ; act : codec configure sur la liaison (BTC_x, 0 = inconnu) ; dbg : une ligne de releve (sans adresse) */
unsigned btcaps_parse(const uint8_t *b, long n, int *act, char *dbg, size_t dn);
void btcaps_want(const char *mac);          /* l'appareil connecte a change (mac vide : plus aucun) ; lance la lecture si besoin */
int  btcaps_get(const char *mac, unsigned *mask, int *act);   /* 1 : lecture faite pour cet appareil ; 0 : en cours, echouee ou autre appareil */
void btcaps_refresh(void);                  /* relit (le codec configure peut changer en cours de liaison) */
int  btcaps_changed(void);                  /* 1 une fois si une lecture a donne un resultat different */
void btcaps_fake(unsigned v);               /* banc d'essai : masque + (codec actif << 16) pour l'appareil actuel */
#endif
