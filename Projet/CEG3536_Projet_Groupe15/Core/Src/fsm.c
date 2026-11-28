/* ---------------------------------------------------------------------------
 * fsm.c — machine à états du véhicule en C (CEG 3536, projet final, partie I)
 *         Base : corrigé du laboratoire 3 ; étendu par le Groupe 15.
 *
 * États : ARRÊT, MARCHE_AVANT, MARCHE_ARRIÈRE, ARRÊT_URGENCE (lab. 2 et 3)
 *         + ARRÊT_ÉVÉNEMENT (partie I), avec une cause (CAUSE_x de lab4.h).
 * Mode  : MANUEL (consigne du potentiomètre) ou AUTONOME (CONSIGNE_AUTO_PCT).
 *
 * Événements (priorité décroissante, énoncé 4.6) :
 *   1. E-Stop        -> ARRÊT_URGENCE dans tous les états (coupure dans l'ISR)
 *   2. défaut        -> ARRÊT_ÉVÉNEMENT, cause DÉFAUT (SW5 en AUTONOME, ou
 *                       module I2C muet dans les deux modes)
 *   3. obstacle      -> ARRÊT_ÉVÉNEMENT, cause OBSTACLE (PIR dans les deux
 *                       modes, SW2 en AUTONOME)
 *   4. feu rouge     -> ARRÊT_ÉVÉNEMENT, cause FEU (SW1 en AUTONOME)
 *   5. fin de trajet -> ARRÊT sans acquittement (SW4 en AUTONOME, en marche)
 *   6. limitation    -> consigne plafonnée à LIMITATION_PCT (SW3 ou humidité)
 *   7. consigne      -> min(consigne demandée, plafond du TouchPad)
 * Sortie de ARRÊT_ÉVÉNEMENT : toutes les causes disparues PUIS Fn (TouchPad
 * autorisé) -> ARRÊT ; aucune reprise automatique (E9).
 * Touches (E4, E5) : refusées si touch_enabled = 0 (« VERROU », compteur) ;
 *   1..9 -> plafond 10..90 %, 0 -> 100 % ; Fn -> acquittement ;
 *   Next/Back -> bascule MANUEL/AUTONOME, en ARRÊT seulement ; bip par touche
 *   acceptée.
 * Sorties : fsm_sorties reste le SEUL endroit qui commande le moteur, les DEL
 * de la Nucleo et l'avertisseur (sauf la coupure de l'ISR E-Stop).
 * ------------------------------------------------------------------------- */
#include "fsm.h"
#include "lab4.h"
#include "tableau.h"

/* variables déclarées extern volatile dans lab1.h / lab2.h */
volatile uint32_t etat;
volatile uint32_t touch_enabled;
volatile uint32_t compteur_transitions;
volatile uint32_t consigne_pct;
volatile uint32_t pwm_pct;

volatile uint32_t touches_refusees;     /* touches ignorées faute d'autorisation (E4) */

static uint32_t consigne_pot;       /* dernière position du potentiomètre (%) */
static uint32_t prochain_sens;      /* 0 : prochain départ en avant           */
static uint32_t rampe_compteur, clignote_compteur, clignote_phase;
static uint32_t bip_compteur;       /* bips répétés sur obstacle (E6)         */
static etat_vehicule_t expose;

/* partie I */
static uint32_t mode, cause, plafond_pct;
static uint32_t ev_feu, ev_obstacle_sim, ev_limitation_sw, ev_defaut_sim, ev_fin;
static uint32_t pir_niveau;         /* niveau de PB9 (1 = mouvement)          */
static uint32_t defaut_comm;        /* adresse du module muet, 0 si aucun     */
static uint32_t hum_limitation;     /* humidité au-delà du seuil (hystérésis) */

static const uint8_t etat_vers_del[5]  = { LED_ROUGE, LED_VERTE, LED_BLEUE, LED_ROUGE, LED_ROUGE };
static const uint8_t etat_vers_dir[5]  = { MOTOR_ARRET, MOTOR_AVANT, MOTOR_ARRIERE, MOTOR_ARRET, MOTOR_ARRET };
static const uint8_t etat_vers_bips[5] = { 1u, 1u, 2u, 0u, 1u };

static bool en_marche(void)
{
    return etat == ETAT_MARCHE_AVANT || etat == ETAT_MARCHE_ARRIERE;
}

/* cause active la plus prioritaire (CAUSE_AUCUNE s'il n'y en a pas) */
static uint32_t cause_active(void)
{
    bool aut = (mode == MODE_AUTONOME);
    if (defaut_comm || (aut && ev_defaut_sim))      return CAUSE_DEFAUT;
    if (pir_niveau || (aut && ev_obstacle_sim))     return CAUSE_OBSTACLE;
    if (aut && ev_feu)                              return CAUSE_FEU;
    return CAUSE_AUCUNE;
}

static bool limitation_active(void)
{
    return (mode == MODE_AUTONOME) && (ev_limitation_sw || hum_limitation);
}

/* consigne appliquée : min(demandée, plafond, limitation) (E5, E8) */
static uint32_t consigne_appliquee(void)
{
    uint32_t c = (mode == MODE_AUTONOME) ? CONSIGNE_AUTO_PCT : consigne_pot;
    if (c > plafond_pct) {
        c = plafond_pct;
    }
    if (limitation_active() && c > LIMITATION_PCT) {
        c = LIMITATION_PCT;
    }
    return c;
}

static void entree_etat(uint32_t nouvel_etat)
{
    etat = nouvel_etat;
    compteur_transitions++;
    pwm_pct = 0u;                               /* la rampe repart de 0        */
    rampe_compteur = 0u;
    (void)motor_set_pwm(0u);                    /* CCR1 = 0 avant le sens      */
    (void)motor_set_dir(etat_vers_dir[nouvel_etat]);  /* MOTOR_ARRET : STB = 0 */
    consigne_pct = en_marche() ? consigne_appliquee() : 0u;
    bip_compteur = 0u;
    buzzer_bip(etat_vers_bips[nouvel_etat]);
}

/* en marche : une cause active impose ARRÊT_ÉVÉNEMENT (la plus prioritaire) ;
 * en ARRÊT_ÉVÉNEMENT : une cause plus prioritaire remplace la cause affichée */
static void verifier_causes(void)
{
    uint32_t c = cause_active();
    if (en_marche() && c != CAUSE_AUCUNE) {
        cause = c;
        entree_etat(ETAT_ARRET_EVENEMENT);
    } else if (etat == ETAT_ARRET_EVENEMENT && c != CAUSE_AUCUNE) {
        cause = c;          /* message de la cause active la plus prioritaire ;
                             * si toutes ont disparu, la dernière reste affichée
                             * jusqu'à l'acquittement par Fn                    */
    }
}

static void acquitter(void)
{
    if (etat == ETAT_ARRET_URGENCE) {
        if (button_raw(BTN_ESTOP) == 0u) {      /* E-Stop relâché              */
            buzzer_continu = 0u;
            cause = CAUSE_AUCUNE;
            entree_etat(ETAT_ARRET);
        }
    } else if (etat == ETAT_ARRET_EVENEMENT) {
        if (cause_active() == CAUSE_AUCUNE) {   /* cause disparue, puis Fn     */
            cause = CAUSE_AUCUNE;
            entree_etat(ETAT_ARRET);
        }
    }
}

void fsm_init(void)
{
    touch_enabled = 0u;
    touches_refusees = 0u;
    consigne_pot = 0u;
    prochain_sens = 0u;
    clignote_compteur = clignote_phase = 0u;
    bip_compteur = 0u;
    mode = MODE_MANUEL;
    cause = CAUSE_AUCUNE;
    plafond_pct = 100u;                         /* valeur après réinitialisation */
    ev_feu = ev_obstacle_sim = ev_limitation_sw = ev_defaut_sim = ev_fin = 0u;
    pir_niveau = defaut_comm = hum_limitation = 0u;
    expose.vitesse_rpm_q16 = 0u;
    expose.sens = SENS_IMMOBILE;
    (void)motor_set_dir(MOTOR_ARRET);
    etat = ETAT_ARRET;
    pwm_pct = 0u;
    consigne_pct = 0u;
    compteur_transitions = 0u;                  /* fsm_init ne compte pas      */
    fsm_sorties();
}

static void traiter_touche(uint32_t k)
{
    if (!touch_enabled) {                       /* TouchPad verrouillé (E4)    */
        touches_refusees++;
        tableau_verrou();
        return;
    }
    if (k <= 9u) {                              /* plafond (E5)                */
        plafond_pct = (k == 0u) ? 100u : k * 10u;
        buzzer_bip(1u);
    } else if (k == (uint32_t)TOUCHE_FN) {      /* acquittement (E6, E8, E9)   */
        buzzer_bip(1u);
        acquitter();
    } else if (k == (uint32_t)TOUCHE_NEXT) {    /* mode : en ARRÊT seulement   */
        if (etat == ETAT_ARRET) {
            mode = (mode == MODE_MANUEL) ? MODE_AUTONOME : MODE_MANUEL;
            ev_feu = ev_obstacle_sim = ev_limitation_sw = ev_defaut_sim = ev_fin = 0u;
            cause = CAUSE_AUCUNE;
            buzzer_bip(1u);
        }
    }
}

static void traiter_commut(uint32_t n)
{
    if (n == SW_PAGE) {                         /* SW8 : page du LCD, deux modes */
        tableau_page_basculer();
        return;
    }
    if (mode != MODE_AUTONOME) {                /* SW1 à SW5 ignorés en MANUEL */
        return;
    }
    switch (n) {
    case SW_FEU:        ev_feu ^= 1u;           break;
    case SW_OBSTACLE:   ev_obstacle_sim ^= 1u;  break;
    case SW_LIMITATION: ev_limitation_sw ^= 1u; break;
    case SW_DEFAUT:     ev_defaut_sim ^= 1u;    break;
    case SW_FIN:
        if (en_marche()) {                      /* fin de trajet : ARRÊT, sans acquittement */
            ev_fin = 1u;
            cause = CAUSE_FIN;
            entree_etat(ETAT_ARRET);
            buzzer_bip(1u);
        }
        break;
    default:
        break;
    }
}

void fsm_traiter(const evq_event_t *e)
{
    switch (e->type) {
    case EV_ESTOP:
        motor_stop_now();                       /* redondant avec l'ISR        */
        pwm_pct = 0u;
        consigne_pct = 0u;
        buzzer_continu = 1u;
        clignote_compteur = 0u;
        clignote_phase = 1u;
        if (etat != ETAT_ARRET_URGENCE) {
            etat = ETAT_ARRET_URGENCE;
            compteur_transitions++;
        }
        break;

    case EV_USER:
        if (etat == ETAT_ARRET) {
            ev_fin = 0u;                        /* la fin s'efface au démarrage */
            cause = CAUSE_AUCUNE;
            entree_etat(prochain_sens ? ETAT_MARCHE_ARRIERE : ETAT_MARCHE_AVANT);
            prochain_sens ^= 1u;
        } else if (en_marche()) {
            entree_etat(ETAT_ARRET);
        }
        /* ARRÊT_URGENCE, ARRÊT_ÉVÉNEMENT : User ignoré (E9) */
        break;

    case EV_TOUCH:                              /* bouton Touch En             */
        if (etat == ETAT_ARRET_URGENCE) {
            acquitter();                        /* secours du laboratoire 3    */
        } else if (etat == ETAT_ARRET_EVENEMENT && cause == CAUSE_DEFAUT
                   && defaut_comm == 0u && cause_active() == CAUSE_AUCUNE) {
            acquitter();                        /* TouchPad muet : Touch En acquitte (E12) */
        } else {
            touch_enabled ^= 1u;
            buzzer_bip(1u);
        }
        break;

    case EV_TOUCHE:
        traiter_touche(e->valeur);
        break;

    case EV_COMMUT:
        traiter_commut(e->valeur);
        break;

    case EV_PIR:                                /* niveau tenu par fsm_pir     */
        pir_niveau = 1u;
        break;

    case EV_DEFAUT:                             /* valeur : adresse muette, ou 0x80 | adresse rétablie */
        if (e->valeur & 0x80u) {
            if (defaut_comm == (e->valeur & 0x7Fu)) {
                defaut_comm = 0u;
            }
        } else {
            defaut_comm = e->valeur;
        }
        break;

    case EV_ENV:                                /* valeur = humidité en 0,1 %  */
        if (e->valeur > HUM_SEUIL_PCT * 10u) {
            hum_limitation = 1u;
        } else if (e->valeur < (HUM_SEUIL_PCT - HUM_HYSTERESIS_PCT) * 10u) {
            hum_limitation = 0u;
        }
        break;

    case EV_CONSIGNE:
        consigne_pot = (e->valeur > 100u) ? 100u : e->valeur;
        break;

    case EV_VITESSE:
        expose.vitesse_rpm_q16 = enc_fronts_vers_rpm_q16(e->valeur);  /* E3 */
        expose.sens = sens_mesure;
        break;

    default:
        break;
    }
    verifier_causes();
}

/* niveau du PIR relu à chaque tick par main.c (PB9) : la cause OBSTACLE dure
 * tant que le signal est haut ; R2 le suit aussi en ARRÊT (E6)              */
void fsm_pir(uint32_t niveau)
{
    if (niveau) {
        pir_niveau = 1u;
    } else if (pir_niveau) {
        pir_niveau = 0u;
    }
}

static void rampe(void)
{
    if (!en_marche()) {
        return;
    }
    consigne_pct = consigne_appliquee();        /* plafond abaissé : rejoint par la rampe */
    if (++rampe_compteur < RAMPE_PAS_MS) {
        return;
    }
    rampe_compteur = 0u;
    if (pwm_pct < consigne_pct) {
        pwm_pct++;
    } else if (pwm_pct > consigne_pct) {
        pwm_pct--;
    } else {
        return;
    }
    (void)motor_set_pwm(pwm_pct);
}

void fsm_sorties(void)
{
    rampe();
    if (etat == ETAT_ARRET_URGENCE) {
        if (++clignote_compteur >= CLIGNOTEMENT_DEMI_MS) {
            clignote_compteur = 0u;
            clignote_phase ^= 1u;
        }
        led_set(clignote_phase ? LED_ROUGE : LED_AUCUNE);
    } else {
        led_set(etat_vers_del[etat]);
    }
    /* obstacle : un bip toutes les BIP_OBSTACLE_MS (E6) */
    if (etat == ETAT_ARRET_EVENEMENT && cause == CAUSE_OBSTACLE) {
        if (++bip_compteur >= BIP_OBSTACLE_MS) {
            bip_compteur = 0u;
            buzzer_bip(1u);
        }
    }
    buzzer_step();
}

const etat_vehicule_t *fsm_etat(void)
{
    uint32_t d = 0u;
    bool aut = (mode == MODE_AUTONOME);

    if (limitation_active())                         d |= DRAPEAU_LIMITATION;
    if (touch_enabled)                               d |= DRAPEAU_TOUCH;
    if (ev_fin)                                      d |= DRAPEAU_FIN;
    if (aut && ev_feu)                               d |= DRAPEAU_FEU;
    if (pir_niveau || (aut && ev_obstacle_sim))      d |= DRAPEAU_OBSTACLE;
    if (defaut_comm || (aut && ev_defaut_sim))       d |= DRAPEAU_DEFAUT;

    expose.etat = etat;
    expose.consigne_pct = consigne_pct;
    expose.pwm_pct = pwm_pct;
    expose.transitions = compteur_transitions;
    expose.mode = mode;
    expose.cause = (etat == ETAT_ARRET_EVENEMENT || (etat == ETAT_ARRET && ev_fin)) ? cause : CAUSE_AUCUNE;
    expose.plafond_pct = plafond_pct;
    expose.drapeaux = d;
    return &expose;
}
