/* ---------------------------------------------------------------------------
 * touchpad.c — contrôleur tactile (CEG 3536, laboratoire 4, E4)
 *              — COMPLÉTÉ (Groupe 15)
 *
 * Repères (énoncé, 4.7 ; registres du contrôleur MPR121, À CONFIRMER dans la
 * fiche technique liée en annexe D du guide) :
 *   1. réinitialisation logicielle : 0x80 <- 0x63 ;
 *   2. mode arrêt : 0x5E <- 0x00 (obligatoire avant toute configuration) ;
 *   3. filtres de la ligne de base : registres 0x2B à 0x40 (valeurs de la note
 *      d'application) ;
 *   4. seuils de l'électrode i : toucher 0x41 + 2i, relâchement 0x42 + 2i
 *      (valeurs de départ 12 et 6) ;
 *   5. mise en service des 12 électrodes : 0x5E <- 0x8C, EN DERNIER.
 * Chaque écriture de registre est une transaction de deux octets de données
 * {registre, valeur}. tp_init est appelée avant la boucle principale : elle
 * peut enchaîner ses transactions (une quarantaine, environ 15 ms).
 * État des touches : registres 0x00 (électrodes 0 à 7) et 0x01 (électrodes 8
 * à 11), lus en UNE transaction (i2c_ecrire_lire) ; ne garder que 12 bits.
 * Vérification au débogueur : relire 0x5E et deux seuils après tp_init.
 *
 * Si le gestionnaire EXTI6 est écrit en C, il se place ici :
 *     void EXTI6_IRQHandler(void) { thi_flag = 1u; <effacer RPR1 et FPR1> }
 * (il n'est alors pas défini dans exti_l4.s).
 * ------------------------------------------------------------------------- */
#include "lab4.h"
#include "i2c.h"
#include "touchpad.h"

/* Table électrode -> touche : À RELEVER (toucher chaque touche et noter le bit
 * qui monte dans l'état lu ; consigner la table dans JOURNAL.md).
 * Valeurs : 0 à 9, TOUCHE_FN, TOUCHE_NEXT ; -1 = électrode sans touche connue. */
/* VALEURS PROVISOIRES (électrode i -> touche i) : à confirmer avec la
 * commande série « k », qui affiche l'état brut K,<bits> à chaque changement. */
const int8_t tp_table[TP_N_ELECTRODES] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, TOUCHE_FN, TOUCHE_NEXT
};

static bool ecrire_reg(uint8_t reg, uint8_t val)
{
    uint8_t d[2] = { reg, val };
    return i2c_ecrire(I2C_ADR_TOUCHPAD, d, 2u) == I2C_OK;
}

/* filtres de la ligne de base (MPR121, note d'application AN3944, valeurs
 * usuelles) : registres 0x2B à 0x35                                         */
static const uint8_t filtres[][2] = {
    { 0x2Bu, 0x01u }, { 0x2Cu, 0x01u }, { 0x2Du, 0x0Eu }, { 0x2Eu, 0x00u },  /* montée   */
    { 0x2Fu, 0x01u }, { 0x30u, 0x05u }, { 0x31u, 0x01u }, { 0x32u, 0x00u },  /* descente */
    { 0x33u, 0x00u }, { 0x34u, 0x00u }, { 0x35u, 0x00u },                    /* contact  */
    { 0x5Bu, 0x00u },                       /* anti-rebond du composant : aucun */
    { 0x5Cu, 0x10u },                       /* CDC 16 µA, 6 échantillons        */
    { 0x5Du, 0x20u },                       /* CDT 0,5 µs, période 1 ms         */
};

bool tp_init(void)
{
    if (!ecrire_reg(0x80u, 0x63u)) {        /* 1. réinitialisation logicielle   */
        return false;
    }
    delay_ms(2u);                           /* hors boucle principale (init)    */
    if (!ecrire_reg(0x5Eu, 0x00u)) {        /* 2. mode arrêt                    */
        return false;
    }
    for (uint32_t i = 0u; i < sizeof filtres / sizeof filtres[0]; i++) {
        if (!ecrire_reg(filtres[i][0], filtres[i][1])) {   /* 3. filtres        */
            return false;
        }
    }
    for (uint32_t i = 0u; i < TP_N_ELECTRODES; i++) {     /* 4. seuils          */
        if (!ecrire_reg((uint8_t)(0x41u + 2u * i), 12u) ||
            !ecrire_reg((uint8_t)(0x42u + 2u * i), 6u)) {
            return false;
        }
    }
    return ecrire_reg(0x5Eu, 0x8Cu);        /* 5. 12 électrodes en service      */
}

bool tp_lire(uint16_t *etat12)
{
    const uint8_t reg = 0x00u;
    uint8_t d[2];
    /* 0x00 et 0x01 en une transaction : 2 + 3 = 5 octets sur le bus (E11) */
    if (i2c_ecrire_lire(I2C_ADR_TOUCHPAD, &reg, 1u, d, 2u) != I2C_OK) {
        return false;
    }
    *etat12 = (uint16_t)((d[0] | ((uint16_t)d[1] << 8)) & 0x0FFFu);
    return true;
}

/* [FOURNI] un seul nouvel appui, et aucune autre électrode touchée */
int32_t tp_touche(uint16_t avant, uint16_t apres)
{
    uint32_t a = (uint32_t)apres & 0x0FFFu;
    uint32_t nouveaux = a & ~(uint32_t)avant;

    if (nouveaux == 0u || (a & (a - 1u)) != 0u) {
        return -1;                      /* rien de nouveau, ou plusieurs touches */
    }
    for (uint32_t i = 0u; i < TP_N_ELECTRODES; i++) {
        if (nouveaux == (1u << i)) {
            return tp_table[i];
        }
    }
    return -1;
}
