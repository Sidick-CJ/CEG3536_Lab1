/* ---------------------------------------------------------------------------
 * trajet.c — suivi d'un trajet défini en distance
 *            (CEG 3536, projet final, E16) — COMPLÉTÉ (Groupe 15)
 * Module sans matériel, testé sur hôte : make trajet dans hote/.
 *
 * Indications :
 *  - conserver la distance en FRONTS (entier de 32 bits : 105 tours valent
 *    78 540 fronts), et n'en déduire les dixièmes de tour qu'à l'affichage :
 *    dist_x10 = fronts x 10 / 748 ;
 *  - calculer une fois, dans trajet_init, la distance totale et, si l'on
 *    veut, la borne de fin de chaque segment en fronts ;
 *  - le segment courant est le premier dont la borne de fin dépasse la
 *    distance parcourue ; aucune notion de temps n'intervient.
 * ------------------------------------------------------------------------- */
#include "trajet.h"

/* Trajet de référence de l'énoncé (section 4.8) : 105 tours — FOURNI        */
const segment_t TRAJET_REF[TRAJET_REF_N] = {
    { 20u, 150u },      /* S1 : démarrage et établissement de la vitesse     */
    { 40u, 250u },      /* S2 : accélération ; arrêt au feu rouge et reprise  */
    { 15u, 100u },      /* S3 : ralentissement marqué                        */
    { 30u, 200u },      /* S4 : nouvelle accélération, puis fin de trajet    */
};

static const segment_t *segments;   /* trajet courant                        */
static uint32_t nb_segments;
static uint32_t fronts_cumules;     /* distance parcourue, en fronts          */
static uint32_t total_fronts;       /* distance totale, en fronts             */

void trajet_init(const segment_t *s, uint32_t n)
{
    segments = s;
    nb_segments = n;
    total_fronts = 0u;
    for (uint32_t i = 0u; i < n; i++) {
        total_fronts += (uint32_t)s[i].tours * FRONTS_PAR_TOUR;
    }
    trajet_reset();
}

void trajet_reset(void)
{
    fronts_cumules = 0u;
}

void trajet_avancer(uint32_t fronts)
{
    if (trajet_fini()) {
        return;
    }
    fronts_cumules += fronts;           /* aucune notion de temps            */
    if (fronts_cumules > total_fronts) {
        fronts_cumules = total_fronts;
    }
}

/* index (0..n-1) du segment courant : premier dont la borne de fin dépasse
 * la distance parcourue ; n - 1 quand le trajet est fini                    */
static uint32_t index_courant(void)
{
    uint32_t fin = 0u;
    for (uint32_t i = 0u; i < nb_segments; i++) {
        fin += (uint32_t)segments[i].tours * FRONTS_PAR_TOUR;
        if (fronts_cumules < fin) {
            return i;
        }
    }
    return (nb_segments > 0u) ? nb_segments - 1u : 0u;
}

uint32_t trajet_consigne_rpm(void)
{
    if (nb_segments == 0u || trajet_fini()) {
        return 0u;
    }
    return segments[index_courant()].consigne_rpm;
}

uint32_t trajet_segment(void)
{
    return (nb_segments == 0u) ? 0u : index_courant() + 1u;
}

uint32_t trajet_nb_segments(void)
{
    return nb_segments;
}

uint32_t trajet_dist_x10(void)
{
    return (uint32_t)(((uint64_t)fronts_cumules * 10u) / FRONTS_PAR_TOUR);
}

uint32_t trajet_total_tours(void)
{
    return total_fronts / FRONTS_PAR_TOUR;
}

bool trajet_fini(void)
{
    return nb_segments > 0u && fronts_cumules >= total_fronts;
}
