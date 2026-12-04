/* ---------------------------------------------------------------------------
 * telem.h — télémétrie LPUART1 (port COM virtuel du ST-LINK)
 *           (CEG 3536, laboratoire 3, E10)
 * Émission par file logicielle vidée à chaque tick (non bloquante) ;
 * réception facultative d'un caractère de commande.
 * ------------------------------------------------------------------------- */
#ifndef TELEM_H
#define TELEM_H

#include <stdint.h>
#include <stdbool.h>
#include "lab3.h"
#include "evq.h"
#include "lab4.h"

void telem_init(uint32_t bauds);
bool telem_put(const char *s);          /* false si la file d'émission est pleine */
void telem_step(void);                  /* à appeler chaque tick : vide la file   */
int  telem_rx(void);                    /* caractère reçu, ou -1                  */
void telem_entete(void);                /* ligne H,... (E1)                        */
/* ligne T,... : colonnes du laboratoire 3, puis (partie I, E10) mode, cause,
 * plafond_pct, env_t_x10, env_h_x10, env_p_x10, i2c_erreurs, ticks_perdus,
 * et la somme de contrôle *HH                                               */
void telem_trame(const etat_vehicule_t *v, int32_t temp_c_x10,
                 uint32_t nb_evenements, uint32_t debordements,
                 const env_mesure_t *m, uint32_t i2c_err, uint32_t perdus,
                 uint32_t evq_max_occ, uint32_t crit_max);
/* partie II (E21) : puis mode_essai, segment, dist_x10, consigne_rpm,
 * code_defaut, evq_max, crit_max_cycles, avant la somme de contrôle        */
uint32_t telem_pertes(void);

/* partie I (E10) : somme de contrôle « *HH\r\n » et ligne de balayage */
char *telem_fin_cs(const char *debut, char *p);   /* ajoute *HH\r\n, retourne la fin */
void  telem_balayage(const uint8_t *adresses, uint32_t n);      /* ligne I,...    */
void  telem_evenement(const evq_event_t *e);   /* E,<ticks_ms>,<type>,<valeur>*HH */            /* caractères refusés (file pleine)       */

/* utilitaires de formatage entier (pas de printf sur la cible) */
char *telem_fmt_u32(char *p, uint32_t v);
char *telem_fmt_i32(char *p, int32_t v);

#endif /* TELEM_H */
