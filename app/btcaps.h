/* btcaps.h : codecs A2DP que le casque connecte accepte, demandes a bluetoothd (socket audio de BlueZ 4, lecture seule).
 * Meme requete que celle du module ALSA a l'ouverture du flux (BT_GET_CAPABILITIES, sans connexion automatique).
 * RAPPORT §37. Le format de la reponse est celui d'audio/ipc.h de BlueZ 4.101 ; non relevee avec un vrai casque a l'ecriture : [?]. */
#ifndef BTCAPS_H
#define BTCAPS_H
#include <stddef.h>
#include <stdint.h>

/* bits renvoyes : 1 << BTC_x (app.h). SBC est obligatoire pour tout casque A2DP. */
unsigned btcaps_parse(const uint8_t *b, long n, char *dbg, size_t dn);     /* 0 : reponse illisible ; dbg : une ligne de releve (sans adresse) */
void btcaps_want(const char *mac);          /* l'appareil connecte a change (mac vide : plus aucun) ; lance la lecture si besoin */
int  btcaps_get(const char *mac, unsigned *mask);   /* 1 : lecture faite pour cet appareil (mask rempli) ; 0 : en cours, echouee ou autre appareil */
void btcaps_fake(unsigned mask);               /* banc d'essai : fixe le resultat pour l'appareil actuel */
#endif
