/* ---------------------------------------------------------------------------
 * env.c — capteur environnemental (CEG 3536, laboratoire 4, E7)
 *         — COMPLÉTÉ (Groupe 15)
 *
 * Repères (énoncé, 4.7 ; capteur BME680, À CONFIRMER dans la fiche technique
 * liée en annexe D du guide) :
 *   - premier octet d'un échange : bit 7 = 1 pour une lecture, 0 pour une
 *     écriture ; les 7 autres bits sont l'adresse du registre dans la page ;
 *   - deux pages, choisies par spi_mem_page (bit 4 du registre 0x73, accessible
 *     dans les deux pages) : page 0 = registres 0x80 à 0xFF, page 1 = registres
 *     0x00 à 0x7F. Changer de page seulement quand c'est nécessaire ;
 *   - identifiant : registre 0xD0 (page 0), valeur attendue 0x61 ;
 *   - coefficients : 25 octets à partir de 0x89 puis 16 octets à partir de
 *     0xE1 (page 0), à ranger dans cet ordre dans un tableau de 41 octets et à
 *     passer à bme680_coef_decoder ;
 *   - mesure forcée, sans capteur de gaz (page 1) : ctrl_hum (0x72) <- 0x01,
 *     ctrl_meas (0x74) <- 0x25 ; attendre que le bit new_data (bit 7) de 0x1D
 *     soit à 1 — quelques millisecondes, comptées en ticks, jamais en boucle
 *     d'attente ; lire en un seul échange les 8 registres 0x1F à 0x26 ;
 *   - conversion : bme680_brut_decoder puis bme680_temperature_c100 (d'abord :
 *     elle calcule t_fine), bme680_pression_pa, bme680_humidite_x1000 ; mettre
 *     à l'échelle de env_mesure_t (0,1 °C ; 0,1 % ; 0,1 hPa).
 * Une lecture de n registres est un échange de n + 1 octets : le premier
 * octet reçu est sans signification.
 * ------------------------------------------------------------------------- */
#include "lab4.h"
#include "spi.h"
#include "bme680_comp.h"
#include "env.h"

#define ENV_ID_ATTENDU      0x61u
#define ENV_ATTENTE_MAX_MS  50u     /* au-delà, la mesure est abandonnée       */

typedef enum {
    ENV_ABSENT,         /* identifiant incorrect : plus aucun échange          */
    ENV_REPOS,          /* attend la prochaine période                         */
    ENV_CONVERSION,     /* mesure lancée, attend new_data                      */
    ENV_CALCUL          /* registres lus : conversion au tick suivant          */
} env_phase_t;

static env_phase_t   phase = ENV_ABSENT;
static bme680_coef_t coef;
static env_mesure_t  derniere;
static uint32_t      nouvelle, nb_mesures, t_phase;
static uint8_t       identifiant;
static uint8_t       page_courante = 0xFFu;   /* inconnue après la réinitialisation */
static uint8_t       brut[BME680_N_BRUT];
static uint32_t      t_mesure;                /* début de la dernière mesure        */

/* ---- accès aux registres (adresse complète 0x00..0xFF) ------------------ */
/* page 0 : registres 0x80 à 0xFF ; page 1 : 0x00 à 0x7F (spi_mem_page,
 * bit 4 de 0x73, registre présent dans les deux pages)                     */
static void choisir_page(uint8_t reg)
{
    uint8_t p = (reg >= 0x80u) ? 0u : 1u;
    if (p != page_courante) {
        uint8_t tx[2] = { 0x73u, (uint8_t)(p << 4) };   /* bit 7 = 0 : écriture */
        spi_echange(tx, (uint8_t *)0, 2u);
        page_courante = p;
    }
}

static void lire_regs(uint8_t reg, uint8_t *d, uint32_t n)
{
    uint8_t tx[1 + 32] = { 0 }, rx[1 + 32];
    if (n > 32u) {
        n = 32u;
    }
    choisir_page(reg);
    tx[0] = (uint8_t)(0x80u | (reg & 0x7Fu));           /* bit 7 = 1 : lecture */
    spi_echange(tx, rx, n + 1u);                        /* rx[0] sans valeur   */
    for (uint32_t i = 0u; i < n; i++) {
        d[i] = rx[i + 1u];
    }
}

bool env_init(void)
{
    uint8_t c[BME680_N_COEF];

    derniere.valide = 0u;
    nouvelle = nb_mesures = 0u;
    identifiant = 0u;
    phase = ENV_ABSENT;
    page_courante = 0xFFu;

    lire_regs(0xD0u, &identifiant, 1u);                 /* identifiant : 0x61  */
    if (identifiant != ENV_ID_ATTENDU) {
        return false;
    }
    lire_regs(0x89u, &c[0], 25u);                       /* 0x89 .. 0xA1        */
    lire_regs(0xE1u, &c[25], 16u);                      /* 0xE1 .. 0xF0        */
    bme680_coef_decoder(c, &coef);
    phase = ENV_REPOS;
    t_phase = t_mesure = ticks_ms - ENV_PERIODE_MS;     /* première mesure tout de suite */
    return true;
}

void env_step(void)
{
    switch (phase) {
    case ENV_REPOS:
        if ((ticks_ms - t_mesure) >= ENV_PERIODE_MS) {
            /* mesure forcée sans gaz (page 1) : ctrl_hum <- 0x01 (x1),
             * puis ctrl_meas <- 0x25 (T x1, P x1, mode forcé) — paires
             * adresse/valeur dans un seul échange                          */
            uint8_t tx[4] = { 0x72u, 0x01u, 0x74u, 0x25u };
            choisir_page(0x72u);
            spi_echange(tx, (uint8_t *)0, 4u);
            t_mesure = t_phase = ticks_ms;
            phase = ENV_CONVERSION;
        }
        break;

    case ENV_CONVERSION:
        if ((ticks_ms - t_phase) >= ENV_ATTENTE_MAX_MS) {
            phase = ENV_REPOS;                          /* abandon             */
        } else if (((ticks_ms - t_mesure) % 5u) == 0u) {  /* relecture toutes les 5 ms */
            uint8_t st;
            lire_regs(0x1Du, &st, 1u);
            if (st & 0x80u) {                           /* new_data            */
                lire_regs(0x1Fu, brut, BME680_N_BRUT);  /* 0x1F .. 0x26        */
                phase = ENV_CALCUL;
            }
        }
        break;

    case ENV_CALCUL: {                                  /* tick à part : calcul */
        uint32_t adc_p, adc_t, adc_h;
        bme680_brut_decoder(brut, &adc_p, &adc_t, &adc_h);
        int32_t  t100 = bme680_temperature_c100(&coef, adc_t);   /* t_fine d'abord */
        uint32_t p_pa = bme680_pression_pa(&coef, adc_p);
        uint32_t h    = bme680_humidite_x1000(&coef, adc_h);
        derniere.t_c10 = (t100 >= 0) ? (t100 + 5) / 10 : (t100 - 5) / 10;
        derniere.p_hpa_x10 = (p_pa + 5u) / 10u;                   /* 10 Pa = 0,1 hPa */
        derniere.h_x10 = (h + 50u) / 100u;                        /* 0,001 % -> 0,1 % */
        derniere.valide = 1u;
        nouvelle = 1u;
        nb_mesures++;
        phase = ENV_REPOS;
        break;
    }

    case ENV_ABSENT:
    default:
        break;
    }
}

/* [FOURNI] */
bool env_mesure(env_mesure_t *m)
{
    if (!nouvelle) {
        return false;
    }
    nouvelle = 0u;
    m->t_c10 = derniere.t_c10;
    m->h_x10 = derniere.h_x10;
    m->p_hpa_x10 = derniere.p_hpa_x10;
    m->valide = derniere.valide;
    return true;
}

uint8_t  env_identifiant(void) { return identifiant; }
uint32_t env_nb_mesures(void)  { return nb_mesures; }
