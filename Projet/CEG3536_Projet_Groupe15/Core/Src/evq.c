/* ---------------------------------------------------------------------------
 * evq.c — file circulaire d'événements (CEG 3536, laboratoire 3 ; projet
 *         final, partie II, E13 et E14) — Groupe 15
 * Tableau fixe de EVQ_CAPACITE (32) éléments, indices tête (lecture) et queue
 * (écriture), compteur d'éléments.
 *
 * Partie II : la file est écrite par des gestionnaires d'interruption et par
 * la boucle principale (seul consommateur). Toute lecture ou modification des
 * indices et du compteur se fait entre crit_entrer et crit_sortir (crit.s),
 * sans aucun appel de fonction dans la section ; sa durée est mesurée
 * (CRIT_MESURER, colonne crit_max_cycles).
 *
 * Politique de débordement (justification dans le rapport) : un événement
 * ordinaire qui arrive dans une file pleine est REJETÉ et compté (l'ordre et
 * le contenu des événements déjà en file sont préservés : la boucle traitera
 * d'abord ce qui est arrivé en premier). Garantie : un événement EV_ESTOP ou
 * EV_DEFAUT n'est jamais rejeté pour faire place : si la file est pleine, il
 * ÉCRASE le plus ancien événement ordinaire (tête), qui est compté comme
 * débordement. Il ne pourrait être perdu que si la tête était elle-même un
 * événement critique, ce qui suppose 32 événements en attente commençant par
 * un E-Stop ou un défaut : ces événements sont alors déjà en file.
 * evq_max relève l'occupation maximale.
 * ------------------------------------------------------------------------- */
#include "evq.h"
#include "projet.h"

static evq_event_t file[EVQ_CAPACITE];
static uint32_t    tete;          /* prochain élément à lire                   */
static uint32_t    queue;         /* prochaine case à écrire                   */
static uint32_t    nombre;        /* éléments présents                         */
static uint32_t    debordements;  /* événements rejetés ou écrasés             */
static uint32_t    total;         /* push acceptés depuis evq_init             */
static uint32_t    occupation_max;/* evq_max (E14)                             */

void evq_init(void)
{
    uint32_t p = crit_entrer();
    tete = queue = nombre = debordements = total = occupation_max = 0u;
    crit_sortir(p);
}

bool evq_push(evq_type_t type, uint32_t valeur, uint32_t t_ms)
{
    bool critique = (type == EV_ESTOP || type == EV_DEFAUT);
    bool accepte = true;

    uint32_t p  = crit_entrer();
    uint32_t t0 = CRIT_CYCLES();
    if (nombre >= EVQ_CAPACITE) {
        debordements++;
        if (critique && file[tete].type != EV_ESTOP && file[tete].type != EV_DEFAUT) {
            tete = (tete + 1u) % EVQ_CAPACITE;  /* écrase le plus ancien      */
            nombre--;
        } else {
            accepte = false;                    /* nouvel événement rejeté    */
        }
    }
    if (accepte) {
        file[queue].type   = type;
        file[queue].valeur = valeur;
        file[queue].t_ms   = t_ms;
        queue = (queue + 1u) % EVQ_CAPACITE;    /* enroulement de l'index     */
        nombre++;
        total++;
        if (nombre > occupation_max) {
            occupation_max = nombre;
        }
    }
    CRIT_MESURER(t0);
    crit_sortir(p);
    return accepte;
}

bool evq_pop(evq_event_t *e)
{
    bool present = false;
    if (e == 0) {
        return false;
    }
    uint32_t p  = crit_entrer();
    uint32_t t0 = CRIT_CYCLES();
    if (nombre != 0u) {
        *e = file[tete];
        tete = (tete + 1u) % EVQ_CAPACITE;
        nombre--;
        present = true;
    }
    CRIT_MESURER(t0);
    crit_sortir(p);
    return present;
}

static uint32_t lire(const uint32_t *v)
{
    uint32_t p = crit_entrer();
    uint32_t x = *v;
    crit_sortir(p);
    return x;
}

uint32_t evq_count(void)        { return lire(&nombre); }
uint32_t evq_debordements(void) { return lire(&debordements); }
uint32_t evq_total(void)        { return lire(&total); }
uint32_t evq_max(void)          { return lire(&occupation_max); }
