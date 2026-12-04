/* ---------------------------------------------------------------------------
 * surv.c — surveillances : sens, encodeur muet, protection thermique
 *          (CEG 3536, projet final, E18, E19) — COMPLÉTÉ (Groupe 15)
 * Module sans matériel, testé sur hôte : make surv dans hote/.
 *
 * Indications :
 *  - deux compteurs en millisecondes (sens opposé, encodeur muet), augmentés
 *    de dt_ms tant que la condition est vraie, remis à zéro sinon ;
 *  - « plus de 500 ms » : le défaut est levé quand le compteur DÉPASSE le
 *    délai, pas quand il l'atteint ;
 *  - deux comparateurs à hystérésis indépendants pour la température : chacun
 *    garde son état tant que la température est entre ses deux seuils.
 * ------------------------------------------------------------------------- */
#include "surv.h"

static uint32_t code;           /* DEFAUT_x mémorisé                         */
static uint32_t ms_sens;        /* durée du sens opposé, ms                  */
static uint32_t ms_muet;        /* durée sans front au-delà de 30 %, ms      */
static uint32_t therm_lim;      /* comparateur 40,0 / 37,0 °C                */
static uint32_t therm_arret;    /* comparateur 50,0 / 45,0 °C                */

void surv_init(void)
{
    code = DEFAUT_AUCUN;
    ms_sens = ms_muet = 0u;
    therm_lim = therm_arret = 0u;
}

void surv_step(const etat_vehicule_t *v, uint32_t sens_mesure, uint32_t fronts,
               int32_t temp_c10, uint32_t dt_ms)
{
    bool avant   = (v->etat == ETAT_MARCHE_AVANT);
    bool arriere = (v->etat == ETAT_MARCHE_ARRIERE);

    /* sens mesuré opposé au sens commandé (SENS_IMMOBILE n'est pas opposé) */
    if ((avant && sens_mesure == SENS_ARRIERE) || (arriere && sens_mesure == SENS_AVANT)) {
        ms_sens += dt_ms;
    } else {
        ms_sens = 0u;
    }
    /* encodeur muet : en marche, commande > 30 % et aucun front            */
    if ((avant || arriere) && v->pwm_pct > SURV_MUET_PWM_PCT && fronts == 0u) {
        ms_muet += dt_ms;
    } else {
        ms_muet = 0u;
    }
    /* « plus de » : le défaut est levé quand le compteur DÉPASSE le délai ;
     * le premier défaut est mémorisé jusqu'à l'acquittement                 */
    if (code == DEFAUT_AUCUN) {
        if (ms_sens > SURV_SENS_MS) {
            code = DEFAUT_SENS;
        } else if (ms_muet > SURV_MUET_MS) {
            code = DEFAUT_ENCODEUR;
        }
    }

    /* deux comparateurs à hystérésis indépendants                           */
    if (temp_c10 >= TEMP_LIMITE_C10) {
        therm_lim = 1u;
    } else if (temp_c10 <= TEMP_LIMITE_FIN_C10) {
        therm_lim = 0u;
    }
    if (temp_c10 >= TEMP_ARRET_C10) {
        therm_arret = 1u;
    } else if (temp_c10 <= TEMP_ARRET_FIN_C10) {
        therm_arret = 0u;
    }
}

uint32_t surv_code(void)
{
    return code;
}

void surv_acquitter(void)
{
    code = DEFAUT_AUCUN;
    ms_sens = ms_muet = 0u;
}

uint32_t surv_thermique(void)
{
    if (therm_arret) {
        return SURV_THERM_ARRET;
    }
    return therm_lim ? SURV_THERM_LIMITATION : SURV_THERM_NORMAL;
}
