/* ---------------------------------------------------------------------------
 * main.c — programme principal en C (CEG 3536, laboratoire 3) — CORRIGÉ
 *
 * Remplace main.s : initialise la couche assembleur (laboratoires 1 et 2),
 * puis les pilotes C (ADC/DMA, LPUART1, DWT), et exécute une boucle cadencée
 * par tick_1ms (E1, E10) :
 *   production d'événements (boutons, E-Stop, encodeur, consigne, télémétrie)
 *   -> consommation par la machine à états -> sorties -> émission série.
 * Commandes série facultatives (un caractère) : z = remise à zéro des
 * compteurs ; t = 40 événements de test (saturation de la file, E12) ;
 * q = autotest de la file (E11) ; b = banc de comparaison L3-A (en ARRÊT).
 * ------------------------------------------------------------------------- */
#include "stm32l552xx.h"
#include "lab3.h"
#include "evq.h"
#include "evq_test.h"
#include "acq.h"
#include "adc_dma.h"
#include "telem.h"
#include "fsm.h"
#include "bench_l3a.h"
#include "lab4.h"
#include "i2c.h"
#include "somme_test.h"
#include "ioexp.h"
#include "tableau.h"
#include "tableau_test.h"
#include "lcd.h"
#include "touchpad.h"
#include "spi.h"
#include "env.h"
#include "projet.h"
#include "crit_test.h"
#include "surv.h"
#include "essai.h"
#include "trajet.h"
#include "automate_gen.h"

/* tampon DMA : ADC_N_MOY échantillons par voie, entrelacés IN1, IN2, ... */
static volatile uint16_t tampon_adc[ADC_N_VOIES * ADC_N_MOY];
static acq_t acq_pot;      /* potentiomètre : 0..100 %                        */
static acq_t acq_temp;     /* température : dixièmes de degré Celsius         */

volatile uint32_t compteur_pas;          /* passages dans la boucle (watch)    */
volatile uint32_t ticks_perdus;          /* ticks manqués par la boucle (E11)  */
volatile uint32_t pas_max_cycles;        /* durée maximale d'un tour de boucle (DWT) */
volatile uint32_t pas_max_bus, pas_max_telem, pas_max_tableau;   /* par type de tick */

void SystemInit(void)
{
    /* horloge MSI 4 MHz de la réinitialisation : rien à faire (HORLOGE_HZ_C) */
}

static void dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static uint8_t i2c_adresses[8];         /* résultat du balayage (T1)          */

/* ---- partie I : extenseurs (E2) ---------------------------------------- */
static ioexp_t  x_del, x_commut;        /* deux instances du même objet       */
static uint8_t  commut_stable;          /* bit à 1 = commutateur enfoncé, validé */
static uint8_t  commut_candidat;        /* dernière lecture (bit à 1 = enfoncé)  */
static uint32_t commut_stable_ms;       /* durée pendant laquelle le candidat est stable */
static uint32_t chenillard;             /* commande « l » : essai des huit DEL (T2) */

/* ---- partie I : TouchPad, PIR, capteurs, défauts de communication ------- */
static uint16_t tp_etat;                /* dernier état des 12 électrodes      */
static uint32_t tp_echecs;              /* lectures en échec consécutives      */
static uint32_t tp_brut;                /* commande « k » : affiche K,<bits>   */
static env_mesure_t env_m;              /* dernière mesure (tableau, télémétrie) */
static uint32_t muet_signale;           /* adresse déjà signalée muette (E12)  */

/* ---- partie II ---------------------------------------------------------- */
static uint32_t init_fait;              /* vérification des ressources faite  */
static uint32_t init_fronts;            /* fronts vus pendant INIT (E22)      */
static uint32_t init_motif;             /* bits : 1 I2C, 2 capteur, 4 ADC, 8 encodeur */
static uint32_t surv_code_prec, surv_therm_prec;
static uint32_t debord_prec;            /* « FILE » à chaque nouveau débordement */
static uint32_t nb_adresses;            /* résultat du balayage                */

/* E22 : cinq adresses I2C, identifiant du capteur, tensions de l'ADC
 * plausibles, aucun front d'encodeur ; motif renvoyé par bits             */
static uint32_t verifier_ressources(void)
{
    static const uint8_t attendues[5] = { I2C_ADR_RVB, I2C_ADR_DEL, I2C_ADR_COMMUT,
                                          I2C_ADR_LCD, I2C_ADR_TOUCHPAD };
    uint32_t motif = 0u;
    for (uint32_t k = 0u; k < 5u; k++) {
        uint32_t vu = 0u;
        for (uint32_t i = 0u; i < nb_adresses; i++) {
            if (i2c_adresses[i] == attendues[k]) vu = 1u;
        }
        if (!vu) motif |= 1u;
    }
    if (nb_adresses != 5u)                         motif |= 1u;
    if (env_identifiant() != 0x61u)        motif |= 2u;
    int32_t tc = acq_valeur(&acq_temp);             /* 0,1 °C                 */
    uint32_t pot = acq_mv(&acq_pot);
    if (tc < 0 || tc > 600 || pot > ADC_VREF_MV)    motif |= 4u;
    if (init_fronts != 0u)                          motif |= 8u;
    return motif;
}

/* E12 : un module est muet après I2C_ERREURS_DEFAUT échecs consécutifs ;
 * EV_DEFAUT porte son adresse, puis 0x80 | adresse quand il répond de nouveau */
static void surveiller_modules(uint32_t t)
{
    uint32_t muet = 0u;
    if (lcd_echecs() >= I2C_ERREURS_DEFAUT)           muet = I2C_ADR_LCD;
    else if (x_del.echecs >= I2C_ERREURS_DEFAUT)      muet = I2C_ADR_DEL;
    else if (x_commut.echecs >= I2C_ERREURS_DEFAUT)   muet = I2C_ADR_COMMUT;
    else if (tp_echecs >= I2C_ERREURS_DEFAUT)         muet = I2C_ADR_TOUCHPAD;
    if (muet != muet_signale) {
        if (muet_signale != 0u) {
            evq_push(EV_DEFAUT, 0x80u | muet_signale, t);     /* rétabli */
        }
        if (muet != 0u) {
            evq_push(EV_DEFAUT, muet, t);                     /* muet    */
        }
        muet_signale = muet;
    }
}

/* anti-rebond (E2) : une lecture toutes les COMMUT_PERIODE_MS ; un nouvel état
 * n'est validé qu'après COMMUT_ANTIREBOND_MS (30 ms) sans changement. Seul le
 * passage relâché -> enfoncé produit un événement EV_COMMUT (1 à 8).         */
static void commut_traiter(uint8_t brut, uint32_t t)
{
    uint8_t enfonce = (uint8_t)~brut;           /* niveau bas = enfoncé        */
    if (enfonce != commut_candidat) {
        commut_candidat = enfonce;
        commut_stable_ms = 0u;
        return;
    }
    if (commut_stable_ms < COMMUT_ANTIREBOND_MS) {
        commut_stable_ms += COMMUT_PERIODE_MS;
        if (commut_stable_ms >= COMMUT_ANTIREBOND_MS) {
            uint8_t nouveaux = (uint8_t)(commut_candidat & ~commut_stable);
            commut_stable = commut_candidat;
            for (uint32_t i = 0u; i < 8u; i++) {
                if (nouveaux & (1u << i)) {
                    evq_push(EV_COMMUT, i + 1u, t);
                }
            }
        }
    }
}

/* T1 : durée d'une écriture de deux octets de données (trois octets sur le bus
 * avec l'adresse, 27 bits, ~290 µs à 95 kHz) mesurée avec DWT, puis écriture
 * vers une adresse inoccupée (0x50) : NACK compté, bus libre ensuite.        */
static void essai_i2c(void);

static void reponse_u32(const char *etiquette, uint32_t v)
{
    char ligne[48];
    char *p = ligne;
    while (*etiquette) *p++ = *etiquette++;
    p = telem_fmt_u32(p, v);
    *p++ = '\r'; *p++ = '\n'; *p = '\0';
    telem_put(ligne);
}

static void essai_i2c(void)
{
    static const uint8_t eteint[2] = { 0xFFu, 0xFFu };   /* DEL toutes éteintes */
    uint32_t c0 = DWT->CYCCNT;
    i2c_statut_t st = i2c_ecrire(I2C_ADR_DEL, eteint, 2u);
    uint32_t cycles = DWT->CYCCNT - c0;
    reponse_u32("W,statut=", (uint32_t)st);
    reponse_u32("W,cycles=", cycles);
    reponse_u32("W,us=", cycles / (HORLOGE_HZ_C / 1000000u));
    /* débit réel du bus : la différence entre une écriture de 2 octets et une
     * écriture de 0 octet (adresse seule) vaut exactement 2 x 9 = 18 périodes
     * de SCL ; le temps du logiciel (préparation, attente de STOPF) s'annule. */
    c0 = DWT->CYCCNT;
    (void)i2c_ecrire(I2C_ADR_DEL, eteint, 0u);
    uint32_t cycles0 = DWT->CYCCNT - c0;
    reponse_u32("W,cycles_0octet=", cycles0);
    if (cycles > cycles0) {
        uint32_t d = cycles - cycles0;                     /* 18 bits          */
        reponse_u32("W,khz_x10=", (18u * HORLOGE_HZ_C / 100u) / (d / 1u) );
    }
    uint32_t e0 = i2c_erreurs();
    st = i2c_ecrire(0x50u, eteint, 1u);                  /* adresse inoccupée   */
    reponse_u32("W,nack_statut=", (uint32_t)st);         /* 1 = I2C_NACK        */
    reponse_u32("W,erreurs_ajoutees=", i2c_erreurs() - e0);
    reponse_u32("W,busy=", (I2C2->ISR & I2C_ISR_BUSY) ? 1u : 0u);
}

int main(void)
{
    uint32_t fenetre = 0u, periode_telem = 0u;
    int32_t  derniere_consigne = -1;
    evq_event_t e;

    /* couche assembleur (sorties en état sûr avant les interruptions) */
    gpio_init();
    buzzer_init();
    motor_init();
    encoder_init();
    estop_init();
    systick_init(1000u);
    /* couche C */
    dwt_init();
    evq_init();
    crit_rafale_init();                        /* EXTI15 : rafale « e » (E14)        */
    essai_init();                              /* mode essai inactif (E20)           */
    surv_code_prec = DEFAUT_AUCUN;
    surv_therm_prec = SURV_THERM_NORMAL;
    debord_prec = 0u;
    init_fait = init_fronts = init_motif = 0u;
    adc_dma_init(tampon_adc, ADC_N_MOY);
    /* potentiomètre : % = mv x 100 / 3300 ; version 2 : zone morte 3 %, hystérésis 2 */
    acq_init(&acq_pot, &tampon_adc[0], ADC_N_VOIES, ADC_N_MOY, 100, (int32_t)ADC_VREF_MV, 0);
    acq_config_filtre(&acq_pot, CONSIGNE_HYSTERESIS, POT_ZONE_MORTE_PCT, 0, 100);
    /* température : t10 = (mv - MV_REF) x (-10900) / 1000 ... en dixièmes :
     * t10 = mv x (-10000) / 10900 + (C10_REF + MV_REF x 10000 / 10900)        */
    acq_init(&acq_temp, &tampon_adc[1], ADC_N_VOIES, ADC_N_MOY,
             -10000, -TEMP_PENTE_UV_PAR_C,
             TEMP_C10_REF + (TEMP_MV_REF * 10000) / (-TEMP_PENTE_UV_PAR_C));
    telem_init(TELEM_BAUDS);
    fsm_init();
    telem_entete();
    /* partie I : bus I2C et balayage (E1, T1) — avant la boucle principale */
    i2c_init();
    nb_adresses = i2c_scan(i2c_adresses, 8u);
    telem_balayage(i2c_adresses, nb_adresses);
    ioexp_init(&x_del, I2C_ADR_DEL);
    ioexp_init(&x_commut, I2C_ADR_COMMUT);
    (void)ioexp_ecrire(&x_commut, 0xFFu);      /* broches des commutateurs en entrée */
    (void)ioexp_ecrire(&x_del, 0xFFu);         /* huit DEL éteintes                  */
    commut_stable = commut_candidat = 0u;
    commut_stable_ms = 0u;
    chenillard = 0u;
    lcd_init();                                /* séquence en ticks, dans lcd_step   */
    reponse_u32("J,tp_init=", tp_init() ? 1u : 0u);   /* 1 = TouchPad configuré */
    tp_etat = 0u; tp_echecs = 0u; tp_brut = 0u;
    env_m.valide = 0u; env_m.ta_c10 = 0;
    muet_signale = 0u;
    exti_l4_init();                            /* EXTI9 (PIR) et EXTI6 (THI)          */
    spi_init();
    (void)env_init();                          /* identifiant 0x61 attendu (T7)       */
    reponse_u32("J,env_id=", env_identifiant());   /* 97 = 0x61                       */
    tableau_init();
    uint32_t t_commut = 0u;
    uint32_t t_tp = 0u;             /* dernière lecture du TouchPad (secours) */
    uint32_t cpt_tableau = 10u;     /* décalé de 10 ticks : jamais le même tick
                                     * que la trame (200 est un multiple de 20) */
    uint32_t t_prec = ticks_ms;
    ticks_perdus = 0u;
    pas_max_cycles = 0u;

    for (;;) {
        if (tick_1ms == 0u) {
            continue;                                   /* attente du tick    */
        }
        tick_1ms = 0u;
        compteur_pas++;
        uint32_t t = ticks_ms;
        uint32_t c_debut = DWT->CYCCNT;
        if ((t - t_prec) > 1u) {
            ticks_perdus += (t - t_prec) - 1u;  /* tour précédent trop long (E11) */
        }
        t_prec = t;

        /* --- producteurs d'événements --- */
        if (button_pressed(BTN_USER))  { evq_push(EV_USER, 0u, t); }
        if (button_pressed(BTN_TOUCH)) { evq_push(EV_TOUCH, 0u, t); }
        if (pir_flag) {                                 /* E6 : front PIR retenu */
            pir_flag = 0u;
            evq_push(EV_PIR, 1u, pir_t_ms);
        }
        fsm_pir((GPIOB->IDR >> 9) & 1u);                /* niveau du PIR (R2)    */
        if (estop_flag) {
            estop_flag = 0u;
            motor_stop_now();                           /* redondant avec l'ISR */
            evq_push(EV_ESTOP, 0u, t);
        }
        if (++fenetre >= REGUL_PERIODE_MS) {          /* fenêtre de 100 ms */
            fenetre = 0u;
            uint32_t fronts = encoder_read(&sens_mesure);
            evq_push(EV_VITESSE, fronts, t);        /* mesure RÉELLE : trajet, régulateur */
            if (!init_fait) {
                init_fronts += fronts;              /* E22 : aucun front en INIT */
            }
            /* surveillances (E18, E19) : valeurs éventuellement injectées */
            surv_step(fsm_etat(), essai_sens(sens_mesure), essai_fronts(fronts),
                      essai_temp_c10(acq_valeur(&acq_temp)), REGUL_PERIODE_MS);
            if (surv_code() != surv_code_prec) {
                surv_code_prec = surv_code();
                if (surv_code_prec != DEFAUT_AUCUN) {
                    evq_push(EV_DEFAUT, EV_DEFAUT_CODE_BASE + surv_code_prec, t);
                }
            }
            if (surv_thermique() != surv_therm_prec) {
                surv_therm_prec = surv_thermique();
                evq_push(EV_THERMIQUE, surv_therm_prec, t);
            }
        }
        /* E22 : vérification des ressources une fois l'ADC stabilisé */
        if (!init_fait && t >= 500u) {
            init_fait = 1u;
            init_motif = verifier_ressources();
            reponse_u32("J,init_motif=", init_motif);   /* 0 = conforme */
            fsm_init_resultat(init_motif ? DEFAUT_INIT : DEFAUT_AUCUN);
        }
        /* débordement de la file : « FILE » pendant 1 s (E14) */
        {
            uint32_t d = evq_debordements();
            if (d != debord_prec) {
                debord_prec = d;
                tableau_file();
            }
        }
        int32_t c = acq_valeur(&acq_pot);
        if (c != derniere_consigne) {
            derniere_consigne = c;
            evq_push(EV_CONSIGNE, (uint32_t)c, t);
        }
        uint32_t tour_telem = 0u;               /* trame formatée à ce tick   */
        if (++periode_telem >= TELEM_PERIODE_MS) {
            periode_telem = 0u;
            evq_push(EV_TELEM, 0u, t);
            tour_telem = 1u;
        }
        adc_dma_step();

        /* --- commandes série facultatives --- */
        int rx = telem_rx();
        if (rx == 'z') {
            evq_init();
            derniere_consigne = -1;
            telem_put("Z,ok\r\n");
        } else if (rx == 't') {
            for (uint32_t i = 0u; i < 40u; i++) { evq_push(EV_TEST, i, t); }
        } else if (rx == 'q') {
            reponse_u32("Q,echecs=", evq_autotest());
        } else if (rx == 'b') {
            if (etat == ETAT_ARRET) {
                reponse_u32("B,ecarts=", bench_l3a());
                reponse_u32("B,cycles_asm=", bench_cycles_asm);
                reponse_u32("B,cycles_c=", bench_cycles_c);
            } else {
                telem_put("B,refuse (ARRET requis)\r\n");
            }
        } else if (rx == 'x') {
            reponse_u32("X,echecs=", somme_autotest());          /* T9 */
        } else if (rx == 'i') {
            telem_balayage(i2c_adresses, i2c_scan(i2c_adresses, 8u));
        } else if (rx == 'w') {
            essai_i2c();                                          /* T1 */
        } else if (rx == 'v') {
            reponse_u32("V,env_id=", env_identifiant());          /* T7 */
            reponse_u32("V,mesures=", env_nb_mesures());
            reponse_u32("V,t_x10=", (uint32_t)env_m.t_c10);
            reponse_u32("V,h_x10=", env_m.h_x10);
            reponse_u32("V,p_x10=", env_m.p_hpa_x10);
        } else if (rx == 'k') {
            tp_brut ^= 1u;                                         /* table des touches */
            reponse_u32("K,brut=", tp_brut);
        } else if (rx == 'd') {
            i2c_simuler_absence(I2C_ADR_LCD, ABSENCE_SIMULEE_MS);   /* E12, T10 */
            telem_put("D,lcd absent 2 s\r\n");
        } else if (rx == 'p') {
            reponse_u32("P,ticks_perdus=", ticks_perdus);            /* E11 */
            reponse_u32("P,pas_max_us=", pas_max_cycles / (HORLOGE_HZ_C / 1000000u));
            reponse_u32("P,max_bus_us=", pas_max_bus / (HORLOGE_HZ_C / 1000000u));
            reponse_u32("P,max_trame_us=", pas_max_telem / (HORLOGE_HZ_C / 1000000u));
            reponse_u32("P,max_tableau_us=", pas_max_tableau / (HORLOGE_HZ_C / 1000000u));
            ticks_perdus = 0u;
            pas_max_cycles = pas_max_bus = pas_max_telem = pas_max_tableau = 0u;
        } else if (rx == 'f') {
            reponse_u32("F,echecs=", tableau_autotest());          /* T3, E11 */
        } else if (rx == 'l') {
            chenillard ^= 1u;                                     /* T2 */
            reponse_u32("L,chenillard=", chenillard);
        } else if (rx == 'm' || ((rx == '1' || rx == '2' || rx == '3' || rx == 'h'
                                   || rx == 's' || rx == 'n') && essai_actif())) {
            /* mode essai et injections (E20) : acceptées en mode essai seulement */
            if (essai_commande((char)rx)) {
                evq_push(EV_ESSAI, (uint32_t)rx, t);
                reponse_u32("M,essai=", essai_actif() ? 1u : 0u);
            }
        } else if (rx == 'n') {                                   /* hors mode essai */
            reponse_u32("N,ecritures_del=", x_del.ecritures);     /* T2 */
            reponse_u32("N,transactions_i2c=", i2c_transactions());
            reponse_u32("N,erreurs_i2c=", i2c_erreurs());
            reponse_u32("N,touches_refusees=", touches_refusees);  /* T4 */
        } else if (rx == 'e') {
            crit_rafale(ESSAI_RAFALE_N);                          /* E14, T11 */
            telem_put("R,rafale 40\r\n");
        } else if (rx == 'r') {
            if (etat == ETAT_ARRET) {                             /* à l'arrêt seulement */
                trajet_reset();
                telem_put("R,trajet 0\r\n");
            } else {
                telem_put("R,refuse (ARRET requis)\r\n");
            }
        } else if (rx == 'c') {
            reponse_u32("C,echecs=", crit_autotest());            /* E13, T11 */
            reponse_u32("C,crit_max_cycles=", crit_max_cycles);
        } else if (rx == 'g') {
            reponse_u32("G,echecs=", automate_autotest());        /* E15, T12 */
            reponse_u32("G,somme=", AUTO_SOMME);
        } else if (rx == 'a') {
            reponse_u32("A,pot_brut=", acq_brut(&acq_pot));
            reponse_u32("A,pot_mv=", acq_mv(&acq_pot));
            reponse_u32("A,temp_brut=", acq_brut(&acq_temp));
            reponse_u32("A,temp_mv=", acq_mv(&acq_temp));
            reponse_u32("A,tours_dma=", adc_dma_tours());
        }

        /* un tick sur 20 est réservé au formatage du tableau de bord : ce
         * tick-là, aucune transaction sur le bus (budget de 1 ms, E11)        */
        uint32_t tour_tableau = (++cpt_tableau >= 20u);
        if (tour_tableau) {
            cpt_tableau = 0u;
        }

        /* --- répartiteur du bus I2C : UNE transaction par tick (énoncé 4.7) ;
         * aucune au tick du tableau ni au tick de la trame (budget de 1 ms) --- */
        if (!tour_tableau && !tour_telem) {
            uint8_t image = chenillard ? (uint8_t)(1u << ((t / 250u) % 8u))
                                       : tableau_image_del();
            uint8_t brut;
            /* THI : drapeau levé par EXTI6, ou ligne encore basse (lecture
             * précédente en échec : la demande n'a pas été retirée)        */
            if (thi_flag || (((GPIOB->IDR >> 6) & 1u) == 0u && (t - t_tp) >= 50u)) {
                uint16_t nouvel;
                thi_flag = 0u;
                t_tp = t;
                if (tp_lire(&nouvel)) {
                    int32_t k = tp_touche(tp_etat, nouvel);
                    if (tp_brut && nouvel != tp_etat) {
                        reponse_u32("K,electrodes=", nouvel);   /* relevé de la table */
                    }
                    tp_etat = nouvel;
                    tp_echecs = 0u;
                    if (k >= 0) {
                        evq_push(EV_TOUCHE, (uint32_t)k, t);
                    }
                } else {
                    tp_echecs++;
                }
            } else if ((t - t_commut) >= COMMUT_PERIODE_MS) {
                t_commut = t;
                if (ioexp_lire(&x_commut, &brut)) {
                    commut_traiter(brut, t);
                }
            } else if (!x_del.sortie_connue || x_del.sortie != (uint8_t)~image) {
                (void)ioexp_ecrire(&x_del, (uint8_t)~image);  /* niveau bas = allumée */
            } else {
                lcd_step();                     /* couleur, curseur ou caractère */
            }
        }

        env_step();                             /* SPI : hors du budget du bus I2C */
        if (env_mesure(&env_m)) {
            evq_push(EV_ENV, essai_hum_x10(env_m.h_x10), t);   /* E7, E20 */
        } else if (essai_actif() && (t % 1000u) == 0u) {
            evq_push(EV_ENV, essai_hum_x10(env_m.h_x10), t);   /* injection « h » */
        }
        surveiller_modules(t);
        tableau_env(&env_m);

        /* --- consommateur : machine à états --- */
        while (evq_pop(&e)) {
            if (e.type == EV_PIR) {
                /* T6 : ligne E horodatée au front (pir_t_ms) ; valeur = délai
                 * en ms entre le front et CCR1 = 0 (exigé : < 100 ms)       */
                fsm_traiter(&e);
                e.valeur = (TIM1->CCR1 == 0u) ? (ticks_ms - e.t_ms) : 9999u;
                telem_evenement(&e);
                continue;
            }
            if (e.type == EV_ESTOP || e.type == EV_TOUCHE
                || e.type == EV_COMMUT || e.type == EV_DEFAUT) {
                telem_evenement(&e);                /* ligne E,... (E10) */
            }
            if (e.type == EV_TELEM) {
                env_m.ta_c10 = acq_valeur(&acq_temp);
                telem_trame(fsm_etat(), acq_valeur(&acq_temp), evq_total(), evq_debordements(),
                            &env_m, i2c_erreurs(), ticks_perdus,
                            evq_max(), crit_max_cycles);
            } else {
                fsm_traiter(&e);
            }
        }
        fsm_sorties();
        /* tableau de bord reformaté toutes les 20 ms (50 fois par seconde,
         * bien plus que les 2 rafraîchissements exigés) : le formatage d'un
         * tour complet ne tient pas dans le même tick qu'une transaction I2C. */
        if (tour_tableau) {
            tableau_step();
        }
        telem_step();
        {
            uint32_t duree = DWT->CYCCNT - c_debut;
            if (duree > pas_max_cycles) {
                pas_max_cycles = duree;
            }
            if (tour_telem) {
                if (duree > pas_max_telem) pas_max_telem = duree;
            } else if (tour_tableau) {
                if (duree > pas_max_tableau) pas_max_tableau = duree;
            } else if (duree > pas_max_bus) {
                pas_max_bus = duree;
            }
        }
    }
}
