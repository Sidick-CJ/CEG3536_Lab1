/* ---------------------------------------------------------------------------
 * essai.c — mode essai : injection de valeurs de capteurs
 *           (CEG 3536, projet final, E20) — COMPLÉTÉ (Groupe 15)
 * Module sans matériel, testé sur hôte : make surv dans hote/.
 * La bascule du mode (commande m) est fournie ; les injections sont à écrire.
 * ------------------------------------------------------------------------- */
#include "essai.h"

static bool     actif;          /* mode essai actif                          */
static bool     inj_temp;       /* 1, 2, 3 : température injectée            */
static int32_t  temp_c10;
static bool     inj_hum;        /* h : humidité injectée (bascule 80 / 40 %)  */
static uint32_t hum_x10;
static bool     inj_sens;       /* s : sens mesuré inversé (bascule)         */
static bool     inj_muet;       /* n : encodeur muet (bascule)               */

static void annuler_injections(void)
{
    inj_temp = inj_hum = inj_sens = inj_muet = false;
    temp_c10 = 0;
    hum_x10 = ESSAI_HUM_BASSE_X10;      /* le premier « h » injecte 80 %     */
}

void essai_init(void)
{
    actif = false;
    annuler_injections();
}

bool essai_actif(void)
{
    return actif;
}

void essai_basculer(void)
{
    actif = !actif;
    if (!actif) {
        annuler_injections();           /* retour aux mesures réelles        */
    }
}

bool essai_commande(char c)
{
    if (c == 'm') {
        essai_basculer();
        return true;
    }
    if (!actif) {
        return false;                   /* injections refusées hors du mode  */
    }
    switch (c) {
    case '1': inj_temp = true; temp_c10 = ESSAI_TEMP_1_C10; return true;
    case '2': inj_temp = true; temp_c10 = ESSAI_TEMP_2_C10; return true;
    case '3': inj_temp = true; temp_c10 = ESSAI_TEMP_3_C10; return true;
    case 'h':
        inj_hum = true;
        hum_x10 = (hum_x10 == ESSAI_HUM_HAUTE_X10) ? ESSAI_HUM_BASSE_X10 : ESSAI_HUM_HAUTE_X10;
        return true;
    case 's': inj_sens = !inj_sens; return true;
    case 'n': inj_muet = !inj_muet; return true;
    default:  return false;
    }
}

int32_t essai_temp_c10(int32_t mesure)
{
    return (actif && inj_temp) ? temp_c10 : mesure;
}

uint32_t essai_hum_x10(uint32_t mesure)
{
    return (actif && inj_hum) ? hum_x10 : mesure;
}

uint32_t essai_sens(uint32_t mesure)
{
    if (!(actif && inj_sens)) {
        return mesure;
    }
    if (mesure == SENS_AVANT) {
        return SENS_ARRIERE;
    }
    if (mesure == SENS_ARRIERE) {
        return SENS_AVANT;
    }
    return mesure;                      /* immobile : rien à inverser        */
}

/* injecté pour surv_step SEULEMENT ; le régulateur et le trajet reçoivent
 * toujours la mesure réelle (voir essai.h)                                  */
uint32_t essai_fronts(uint32_t mesure)
{
    return (actif && inj_muet) ? 0u : mesure;
}
