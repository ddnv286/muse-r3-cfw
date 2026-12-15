/* hang.h : chien de garde passif. Si l'interface ou le moteur audio ne tourne plus, une fiche est ajoutee a
 * R3_RESCUE/Diagnostics/hang.log sur la carte (le journal normal est en RAM et disparait au redemarrage). N'arrete rien. */
#ifndef HANG_H
#define HANG_H
void hang_init(const char *log);                 /* log : journal en RAM, dont la fin est recopiee dans la fiche */
void hang_ui(void);                              /* un tour de la boucle principale */
void hang_audio(int busy);                       /* un tour du moteur ; 0 : il va dormir en attendant un ordre */
void hang_note(const char *what, const char *path, unsigned ms);   /* dernier travail long du moteur */
#endif
