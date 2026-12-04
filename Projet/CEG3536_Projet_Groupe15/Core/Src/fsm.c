/* ---------------------------------------------------------------------------
 * fsm.c — machine à états du véhicule (CEG 3536, projet final, partie II, E15)
 *         Groupe 15. La fonction de transition est le C GÉNÉRÉ par
 *         outils/automate.py à partir de hote/automate/automate.json
 *         (automate_gen.c, intégré sans retouche). Ce fichier n'a que trois
 *         responsabilités (outils/LISEZMOI.md, « Du modèle au véhicule ») :
 *
 *   1. TRADUIRE chaque événement de la file, avec ses gardes, en entrées du
 *      modèle ; les conditions encore actives (défaut, thermique, obstacle,
 *      feu) sont ajoutées au masque, et automate_choisir retient la plus
 *      prioritaire (ordre de l'énoncé 4.6) ;
 *   2. APPELER automate_transition ;
 *   3. APPLIQUER les sorties de l'état obtenu, en un seul endroit
 *      (entree_etat à chaque changement, fsm_sorties à chaque tick).
 *
 * Correspondance modèle -> colonne <etat> de la télémétrie :
 *   INIT -> ETAT_INIT (5) ; PRET -> ETAT_ARRET (0) ;
 *   MANUEL ou AUTONOME -> ETAT_MARCHE_AVANT (1) ou ETAT_MARCHE_ARRIERE (2)
 *   selon le sens choisi au départ (alternance, variable bornée) ;
 *   ARRET_EVENEMENT -> 4 (cause THERMIQUE, OBSTACLE ou FEU) ;
 *   ARRET_URGENCE -> 3 ; DEFAUT -> ETAT_DEFAUT (6).
 * ------------------------------------------------------------------------- */
#include "fsm.h"
#include "projet.h"
#include "tableau.h"
#include "automate_gen.h"
#include "trajet.h"
#include "regul.h"
#include "surv.h"
#include "essai.h"

/* variables déclarées extern volatile dans lab1.h / lab2.h */
volatile uint32_t etat;
volatile uint32_t touch_enabled;
volatile uint32_t compteur_transitions;
volatile uint32_t consigne_pct;
volatile uint32_t pwm_pct;

volatile uint32_t touches_refusees;     /* E4 */

static auto_etat_t    ae;               /* état du modèle                      */
static auto_sorties_t so;               /* sorties de l'état (Moore)           */
static uint32_t prochain_sens;          /* 0 : prochain départ en avant        */
static uint32_t sens_marche;            /* ETAT_MARCHE_AVANT ou _ARRIERE       */
static uint32_t rampe_compteur, clignote_compteur, clignote_phase, bip_compteur;
static etat_vehicule_t expose;

static uint32_t mode, cause, plafond_pct;
static uint32_t ev_feu, ev_obstacle_sim, ev_limitation_sw, ev_defaut_sim, ev_fin;
static uint32_t pir_niveau;             /* niveau de PB9                       */
static uint32_t defaut_comm;            /* adresse du module muet, 0 sinon     */
static uint32_t dernier_muet;           /* dernier module signalé muet         */
static uint32_t defaut_partie2;         /* DEFAUT_INIT, _SENS, _ENCODEUR       */
static uint32_t therm_niveau;           /* SURV_THERM_x                        */
static uint32_t hum_limitation;
static uint32_t consigne_pot;           /* % du potentiomètre                  */
static uint32_t commande_auto;          /* commande du régulateur (%)          */
static uint32_t consigne_rpm_eff;       /* consigne AUTONOME appliquée         */
static uint32_t rpm_mesure;             /* dernière vitesse, tr/min            */
static regul_t  regul;

/* ---- conditions actives (niveaux) -------------------------------------- */
static bool aut(void) { return mode == MODE_AUTONOME; }

static uint32_t code_defaut(void)
{
    if (defaut_partie2)            return defaut_partie2;
    if (defaut_comm)               return DEFAUT_I2C;
    if (aut() && ev_defaut_sim)    return DEFAUT_SIMULE;
    return DEFAUT_AUCUN;
}

static bool obstacle_actif(void)  { return pir_niveau || (aut() && ev_obstacle_sim); }
static bool feu_actif(void)       { return aut() && ev_feu; }
static bool thermique_actif(void) { return therm_niveau == SURV_THERM_ARRET; }

static bool limitation_active(void)
{
    return therm_niveau == SURV_THERM_LIMITATION
        || (aut() && (ev_limitation_sw || hum_limitation));
}

/* masque des conditions encore vraies (bit i = entrée i du modèle) */
static uint32_t masque_conditions(void)
{
    uint32_t m = 0u;
    if (code_defaut() != DEFAUT_AUCUN) m |= 1u << AUTO_ENTREE_DEFAUT;
    if (thermique_actif())             m |= 1u << AUTO_ENTREE_THERMIQUE;
    if (obstacle_actif())              m |= 1u << AUTO_ENTREE_OBSTACLE;
    if (feu_actif())                   m |= 1u << AUTO_ENTREE_FEU;
    return m;
}

/* cause affichée en ARRÊT_ÉVÉNEMENT : la plus prioritaire encore active */
static void mettre_a_jour_cause(void)
{
    if (thermique_actif())     cause = CAUSE_THERMIQUE;
    else if (obstacle_actif()) cause = CAUSE_OBSTACLE;
    else if (feu_actif())      cause = CAUSE_FEU;
    /* toutes disparues : la dernière reste affichée jusqu'à l'acquittement */
}

/* ---- consignes ----------------------------------------------------------- */
static uint32_t plafond_effectif(void)
{
    uint32_t p = plafond_pct;
    if (limitation_active() && p > LIMITATION_PCT) {
        p = LIMITATION_PCT;
    }
    return p;
}

static uint32_t consigne_appliquee(void)       /* % : cible de la rampe      */
{
    if (ae == AUTO_ETAT_AUTONOME) {
        return commande_auto;                  /* sortie du régulateur       */
    }
    uint32_t c = consigne_pot, p = plafond_effectif();
    return (c > p) ? p : c;                    /* MANUEL : boucle ouverte    */
}

/* ---- 3. application des sorties (changement d'état) --------------------- */
static uint32_t code_etat(auto_etat_t x)
{
    switch (x) {
    case AUTO_ETAT_INIT:            return ETAT_INIT;
    case AUTO_ETAT_PRET:            return ETAT_ARRET;
    case AUTO_ETAT_MANUEL:
    case AUTO_ETAT_AUTONOME:        return sens_marche;
    case AUTO_ETAT_ARRET_EVENEMENT: return ETAT_ARRET_EVENEMENT;
    case AUTO_ETAT_ARRET_URGENCE:   return ETAT_ARRET_URGENCE;
    case AUTO_ETAT_DEFAUT:          return ETAT_DEFAUT;
    default:                        return ETAT_ARRET;
    }
}

static void entree_etat(auto_etat_t ancien)
{
    etat = code_etat(ae);
    compteur_transitions++;
    pwm_pct = 0u;
    rampe_compteur = 0u;
    bip_compteur = 0u;
    (void)motor_set_pwm(0u);                   /* CCR1 = 0 avant le sens     */
    if (so.moteur) {
        (void)motor_set_dir((sens_marche == ETAT_MARCHE_AVANT) ? MOTOR_AVANT : MOTOR_ARRIERE);
    } else {
        (void)motor_set_dir(MOTOR_ARRET);      /* STB = 0                    */
    }
    regul_reset(&regul);
    commande_auto = 0u;
    consigne_pct = so.moteur ? consigne_appliquee() : 0u;
    buzzer_continu = so.son_continu;
    clignote_compteur = 0u;
    clignote_phase = 1u;
    switch (ae) {                              /* bips d'entrée (lab. 2)     */
    case AUTO_ETAT_MANUEL:
    case AUTO_ETAT_AUTONOME:
        buzzer_bip(sens_marche == ETAT_MARCHE_AVANT ? 1u : 2u);
        break;
    case AUTO_ETAT_PRET:
    case AUTO_ETAT_ARRET_EVENEMENT:
    case AUTO_ETAT_DEFAUT:
        buzzer_bip(1u);
        break;
    default:
        break;
    }
    if (ancien == AUTO_ETAT_DEFAUT) {
        surv_acquitter();                      /* défaut mémorisé effacé     */
        defaut_partie2 = DEFAUT_AUCUN;
    }
}

/* ---- 2. appel de la transition générée ---------------------------------- */
static void appliquer(uint32_t masque_evenement)
{
    uint32_t m = masque_evenement;
    auto_etat_t ancien = ae;
    /* hors d'INIT, les conditions encore actives s'ajoutent au masque ; en
     * INIT, seuls INIT_OK et DEFAUT (vérification des ressources) comptent */
    if (ae != AUTO_ETAT_INIT) {
        m |= masque_conditions();
    }
    auto_entree_t x = automate_choisir(m);
    if (x == AUTO_N_ENTREES) {
        return;
    }
    if (ae == AUTO_ETAT_PRET
        && (x == AUTO_ENTREE_DEMARRER_MANUEL || x == AUTO_ENTREE_DEMARRER_AUTONOME)) {
        sens_marche = prochain_sens ? ETAT_MARCHE_ARRIERE : ETAT_MARCHE_AVANT;
        prochain_sens ^= 1u;
        ev_fin = 0u;
        cause = CAUSE_AUCUNE;
    }
    ae = automate_transition(ae, x, &so);
    if (ae == AUTO_ETAT_ARRET_EVENEMENT) {
        mettre_a_jour_cause();
    }
    if (ae != ancien) {
        if (ae == AUTO_ETAT_PRET) {
            if (x == AUTO_ENTREE_FIN) {
                ev_fin = 1u;                   /* Y4, « FIN », bip court     */
                cause = CAUSE_FIN;
            } else {
                cause = CAUSE_AUCUNE;
            }
        }
        entree_etat(ancien);
    }
}

/* gardes de l'acquittement (Fn, ou Touch En en secours) */
static bool acquittement_valide(void)
{
    switch (ae) {
    case AUTO_ETAT_ARRET_URGENCE:
        return button_raw(BTN_ESTOP) == 0u;    /* E-Stop relâché             */
    case AUTO_ETAT_ARRET_EVENEMENT:
        return masque_conditions() == 0u;      /* toutes les causes disparues */
    case AUTO_ETAT_DEFAUT:
        /* défauts de niveau (module muet, SW5) disparus ; les défauts de
         * sens et d'encodeur sont mémorisés et s'effacent à l'acquittement */
        return defaut_comm == 0u && !(aut() && ev_defaut_sim);
    default:
        return false;
    }
}

/* ---- initialisation ------------------------------------------------------ */
void fsm_init(void)
{
    touch_enabled = 0u;
    touches_refusees = 0u;
    prochain_sens = 0u;
    sens_marche = ETAT_MARCHE_AVANT;
    mode = MODE_MANUEL;
    cause = CAUSE_AUCUNE;
    plafond_pct = 100u;
    ev_feu = ev_obstacle_sim = ev_limitation_sw = ev_defaut_sim = ev_fin = 0u;
    pir_niveau = defaut_comm = dernier_muet = defaut_partie2 = hum_limitation = 0u;
    therm_niveau = SURV_THERM_NORMAL;
    consigne_pot = commande_auto = consigne_rpm_eff = rpm_mesure = 0u;
    regul_init(&regul, REGUL_KP_Q8, REGUL_KI_Q8);
    trajet_init(TRAJET_REF, TRAJET_REF_N);
    surv_init();
    expose.vitesse_rpm_q16 = 0u;
    expose.sens = SENS_IMMOBILE;
    ae = AUTO_ETAT_INITIAL;                    /* INIT : moteur à l'arrêt    */
    automate_sorties(ae, &so);
    (void)motor_set_pwm(0u);
    (void)motor_set_dir(MOTOR_ARRET);
    etat = ETAT_INIT;
    pwm_pct = 0u;
    consigne_pct = 0u;
    compteur_transitions = 0u;
    fsm_sorties();
}

/* résultat de la vérification des ressources (E22), appelé par main.c */
void fsm_init_resultat(uint32_t code)
{
    if (code == DEFAUT_AUCUN) {
        appliquer(1u << AUTO_ENTREE_INIT_OK);
    } else {
        defaut_partie2 = code;                 /* motif affiché et télémétrie */
        appliquer(1u << AUTO_ENTREE_DEFAUT);
    }
}

/* ---- 1. traduction des événements ---------------------------------------- */
static void traiter_touche(uint32_t k)
{
    if (!touch_enabled) {                      /* TouchPad verrouillé (E4)   */
        touches_refusees++;
        tableau_verrou();
        return;
    }
    if (k <= 9u) {                             /* plafond (E5)               */
        plafond_pct = (k == 0u) ? 100u : k * 10u;
        buzzer_bip(1u);
    } else if (k == (uint32_t)TOUCHE_FN) {     /* acquittement               */
        buzzer_bip(1u);
        if (acquittement_valide()) {
            appliquer(1u << AUTO_ENTREE_ACQUIT);
        }
    } else if (k == (uint32_t)TOUCHE_NEXT) {   /* mode : en PRÊT seulement   */
        if (ae == AUTO_ETAT_PRET) {
            mode = aut() ? MODE_MANUEL : MODE_AUTONOME;
            ev_feu = ev_obstacle_sim = ev_limitation_sw = ev_defaut_sim = 0u;
            buzzer_bip(1u);
        }
    }
}

static void traiter_commut(uint32_t n)
{
    if (n == SW_PAGE) {                        /* SW8 : page, deux modes     */
        tableau_page_basculer();
        return;
    }
    if (n == SW_ESSAI) {                       /* SW7 : mode essai (E20)     */
        essai_basculer();
        return;
    }
    if (n == SW_TRAJET) {                      /* SW6 : trajet à zéro, à l'arrêt */
        if (ae == AUTO_ETAT_PRET) {
            trajet_reset();
            ev_fin = 0u;
            if (cause == CAUSE_FIN) {
                cause = CAUSE_AUCUNE;
            }
            buzzer_bip(1u);
        }
        return;
    }
    if (!aut()) {                              /* SW1 à SW5 ignorés en MANUEL */
        return;
    }
    switch (n) {
    case SW_FEU:        ev_feu ^= 1u;           break;
    case SW_OBSTACLE:   ev_obstacle_sim ^= 1u;  break;
    case SW_LIMITATION: ev_limitation_sw ^= 1u; break;
    case SW_DEFAUT:     ev_defaut_sim ^= 1u;    break;
    case SW_FIN:
        if (ae == AUTO_ETAT_AUTONOME) {
            appliquer(1u << AUTO_ENTREE_FIN);
        }
        return;
    default:
        break;
    }
    appliquer(0u);                             /* conditions réévaluées       */
}

/* fenêtre de 100 ms : distance et régulation sur la mesure RÉELLE */
static void traiter_vitesse(uint32_t fronts)
{
    /* routine du laboratoire 3 (fenêtre de 250 ms) gardée et corrigée x 5 / 2
     * pour la fenêtre de 100 ms : 21 028 x 5 / 2 = 52 570 ~ RPM_Q16_K_100MS */
    uint32_t q16 = (enc_fronts_vers_rpm_q16(fronts) * 5u) / 2u;
    expose.vitesse_rpm_q16 = q16;
    expose.sens = sens_mesure;
    rpm_mesure = (q16 + 32768u) >> 16;

    if (ae == AUTO_ETAT_AUTONOME) {
        trajet_avancer(fronts);
        uint32_t p = plafond_effectif();
        uint32_t plafond_rpm = (p * VITESSE_MAX_RPM) / 100u;
        uint32_t c = trajet_consigne_rpm();
        consigne_rpm_eff = (c > plafond_rpm) ? plafond_rpm : c;
        commande_auto = regul_step(&regul, consigne_rpm_eff, rpm_mesure, p);
        if (trajet_fini()) {
            appliquer(1u << AUTO_ENTREE_FIN);  /* fin sur la distance totale */
        }
    }
}

void fsm_traiter(const evq_event_t *e)
{
    switch (e->type) {
    case EV_ESTOP:
        motor_stop_now();                      /* redondant avec l'ISR       */
        pwm_pct = 0u;
        consigne_pct = 0u;
        appliquer(1u << AUTO_ENTREE_ESTOP);
        break;

    case EV_USER:
        if (ae == AUTO_ETAT_PRET) {
            appliquer(1u << (aut() ? AUTO_ENTREE_DEMARRER_AUTONOME : AUTO_ENTREE_DEMARRER_MANUEL));
        } else if (ae == AUTO_ETAT_MANUEL || ae == AUTO_ETAT_AUTONOME) {
            appliquer(1u << AUTO_ENTREE_ARRET_USER);
        }
        break;

    case EV_TOUCH:                             /* bouton Touch En            */
        if ((ae == AUTO_ETAT_ARRET_URGENCE
             || (ae == AUTO_ETAT_DEFAUT && dernier_muet == I2C_ADR_TOUCHPAD))
            && acquittement_valide()) {
            appliquer(1u << AUTO_ENTREE_ACQUIT);   /* secours (E12, E18)     */
        } else {
            touch_enabled ^= 1u;
            buzzer_bip(1u);
        }
        break;

    case EV_TOUCHE:  traiter_touche(e->valeur); break;
    case EV_COMMUT:  traiter_commut(e->valeur); break;

    case EV_PIR:
        pir_niveau = 1u;
        appliquer(1u << AUTO_ENTREE_OBSTACLE);
        break;

    case EV_DEFAUT:
        if (e->valeur >= EV_DEFAUT_CODE_BASE) {           /* partie II       */
            defaut_partie2 = e->valeur - EV_DEFAUT_CODE_BASE;
        } else if (e->valeur & 0x80u) {                   /* module rétabli  */
            if (defaut_comm == (e->valeur & 0x7Fu)) {
                defaut_comm = 0u;
            }
        } else {                                          /* module muet     */
            defaut_comm = e->valeur;
            dernier_muet = e->valeur;
        }
        appliquer(0u);
        break;

    case EV_THERMIQUE:
        therm_niveau = e->valeur;
        appliquer(0u);
        break;

    case EV_FIN:
        appliquer(1u << AUTO_ENTREE_FIN);
        break;

    case EV_ENV:                               /* humidité, 0,1 %            */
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
        traiter_vitesse(e->valeur);
        break;

    default:
        break;
    }
}

/* niveau du PIR (PB9), relu à chaque tick par main.c : la cause OBSTACLE
 * dure tant que le signal est haut ; R2 le suit aussi à l'arrêt (E6)       */
void fsm_pir(uint32_t niveau)
{
    pir_niveau = niveau ? 1u : 0u;
}

/* ---- 3. sorties à chaque tick (seul endroit) ----------------------------- */
static void rampe(void)
{
    if (!so.moteur) {
        return;
    }
    consigne_pct = consigne_appliquee();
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
    if (so.clignote) {                          /* rouge clignotant à 2 Hz    */
        if (++clignote_compteur >= CLIGNOTEMENT_DEMI_MS) {
            clignote_compteur = 0u;
            clignote_phase ^= 1u;
        }
        led_set(clignote_phase ? LED_ROUGE : LED_AUCUNE);
    } else if (so.del_rouge) {
        led_set(LED_ROUGE);
    } else {
        led_set(sens_marche == ETAT_MARCHE_AVANT ? LED_VERTE : LED_BLEUE);
    }
    buzzer_continu = so.son_continu;
    /* bips répétés : obstacle ou thermique (E6, E19) */
    if (ae == AUTO_ETAT_ARRET_EVENEMENT && (cause == CAUSE_OBSTACLE || cause == CAUSE_THERMIQUE)) {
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
    if (limitation_active())                         d |= DRAPEAU_LIMITATION;
    if (touch_enabled)                               d |= DRAPEAU_TOUCH;
    if (ev_fin)                                      d |= DRAPEAU_FIN;
    if (feu_actif())                                 d |= DRAPEAU_FEU;
    if (obstacle_actif())                            d |= DRAPEAU_OBSTACLE;
    if (so.del_r3 || code_defaut() != DEFAUT_AUCUN)  d |= DRAPEAU_DEFAUT;
    if (ae == AUTO_ETAT_ARRET_EVENEMENT && cause == CAUSE_THERMIQUE) d |= DRAPEAU_THERMIQUE;
    if (essai_actif())                               d |= DRAPEAU_ESSAI;

    expose.etat = etat;
    expose.consigne_pct = (ae == AUTO_ETAT_AUTONOME)
                        ? (consigne_rpm_eff * 100u) / VITESSE_MAX_RPM : consigne_pct;
    expose.pwm_pct = pwm_pct;
    expose.transitions = compteur_transitions;
    expose.mode = mode;
    expose.cause = (ae == AUTO_ETAT_ARRET_EVENEMENT || (ae == AUTO_ETAT_PRET && ev_fin))
                 ? cause : CAUSE_AUCUNE;
    expose.plafond_pct = plafond_pct;
    expose.drapeaux = d;
    expose.consigne_rpm = (ae == AUTO_ETAT_AUTONOME) ? consigne_rpm_eff : 0u;
    expose.segment = aut() ? trajet_segment() : 0u;
    expose.dist_x10 = trajet_dist_x10();
    expose.code_defaut = code_defaut();
    expose.mode_essai = essai_actif() ? 1u : 0u;
    return &expose;
}
