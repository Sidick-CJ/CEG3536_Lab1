/* ---------------------------------------------------------------------------
 * tableau.c — formatage du tableau de bord (CEG 3536, laboratoire 4, E3, E8)
 *             — COMPLÉTÉ (Groupe 15)
 * AUCUN accès matériel, aucun en-tête CMSIS, pas de printf : ce fichier est
 * compilé tel quel sur la cible et sur hôte (hote/test_tableau.c, E11).
 * Les formats sont définis dans tableau.h ; l'autotest (tableau_test.c) en
 * vérifie six cas — les faire passer sur hôte AVANT de brancher l'afficheur.
 * ------------------------------------------------------------------------- */
/* E11 (ticks_perdus = 0) : à -O0 et 4 MHz, le formatage des deux lignes du LCD dépasse
 * le budget de 1 ms d'un tick. Ce module seul est compilé en -O2 ; les autres
 * fichiers restent en -O0 pour le débogage (Groupe 15, 27 nov.).            */
#pragma GCC optimize ("O2")
#include "tableau.h"
#include "projet.h"

/* [FOURNI] remplit une ligne de 16 espaces, terminée par '\0' */
static void ligne_vide(char l[17])
{
    for (uint32_t i = 0u; i < 16u; i++) {
        l[i] = ' ';
    }
    l[16] = '\0';
}

/* [FOURNI] copie s dans l à partir de la colonne col, sans dépasser 16 ni
 * écrire le '\0' de s ; retourne la colonne qui suit                          */
static uint32_t placer(char l[17], uint32_t col, const char *s)
{
    while (*s != '\0' && col < 16u) {
        l[col++] = *s++;
    }
    return col;
}

/* Écrit x10 / 10 avec une décimale, cadré à droite sur largeur caractères, à
 * partir de la colonne col ; retourne la colonne qui suit.
 * Exemples (largeur 6) : 2453 -> " 245.3" ; 0 -> "   0.0" ; -52 -> "  -5.2".
 * Chiffres produits de droite à gauche ; ce qui dépasse la largeur est perdu. */
static uint32_t placer_fixe1(char l[17], uint32_t col, int32_t x10, uint32_t largeur)
{
    char tmp[16];
    uint32_t n = 0u;
    uint32_t u = (x10 < 0) ? (uint32_t)(-x10) : (uint32_t)x10;

    tmp[n++] = (char)('0' + u % 10u);           /* décimale                    */
    tmp[n++] = '.';
    u /= 10u;
    do {
        tmp[n++] = (char)('0' + u % 10u);       /* partie entière (au moins 0) */
        u /= 10u;
    } while (u != 0u && n < sizeof tmp - 1u);
    if (x10 < 0) {
        tmp[n++] = '-';
    }
    for (uint32_t i = 0u; i < largeur; i++) {   /* de droite à gauche          */
        uint32_t c = col + largeur - 1u - i;
        if (c < 16u) {
            l[c] = (i < n) ? tmp[i] : ' ';
        }
    }
    return col + largeur;
}

/* entier non signé sur exactement n chiffres (zéros à gauche) */
static uint32_t placer_n(char l[17], uint32_t col, uint32_t v, uint32_t n)
{
    for (uint32_t i = 0u; i < n; i++) {
        uint32_t c = col + n - 1u - i;
        if (c < 16u) {
            l[c] = (char)('0' + v % 10u);
        }
        v /= 10u;
    }
    return col + n;
}

static const char *texte_etat(const etat_vehicule_t *v)
{
    switch (v->etat) {
    case ETAT_ARRET:          return (v->cause == CAUSE_FIN) ? "FIN" : "ARRET";
    case ETAT_MARCHE_AVANT:
    case ETAT_MARCHE_ARRIERE: return "MARCHE";
    case ETAT_ARRET_URGENCE:  return "URGENCE";
    case ETAT_INIT:           return "INIT";            /* partie II (E22)     */
    case ETAT_DEFAUT:         return "DEFAUT";          /* partie II (E18)     */
    case ETAT_ARRET_EVENEMENT:
        switch (v->cause) {
        case CAUSE_OBSTACLE:  return "OBSTACLE";
        case CAUSE_FEU:       return "FEU ROUGE";
        case CAUSE_DEFAUT:    return "DEFAUT";
        case CAUSE_THERMIQUE: return "THERMIQUE";
        default:              return "ARRET";
        }
    default:                  return "?";
    }
}

static void ligne_conduite_1(const etat_vehicule_t *v, char l1[17])
{
    uint32_t col = placer(l1, 0u, (v->mode == MODE_AUTONOME) ? "AUT" : "MAN");
    if (v->drapeaux & DRAPEAU_ESSAI) {
        l1[col] = '*';                          /* mode essai : « AUT*AV » (E20) */
    }
    col = placer(l1, col + 1u, (v->etat == ETAT_MARCHE_AVANT) ? "AV"
                             : (v->etat == ETAT_MARCHE_ARRIERE) ? "AR" : "--");
    col = placer(l1, col + 1u, texte_etat(v));
    if (v->etat == ETAT_DEFAUT && v->code_defaut != 0u && col + 1u < 16u) {
        l1[col + 1u] = (char)('0' + v->code_defaut % 10u);   /* motif (E22) */
    }
}

static void ligne_conduite_2(const etat_vehicule_t *v, char l2[17])
{
    uint32_t c = v->consigne_pct > 999u ? 999u : v->consigne_pct;
    uint32_t rpm_x10 = (uint32_t)(((uint64_t)v->vitesse_rpm_q16 * 10u + 32768u) >> 16);
    uint32_t col;

    l2[0] = 'C';
    col = placer_n(l2, 1u, c, 3u);
    l2[col++] = '%';
    col++;                                      /* espace                      */
    l2[col++] = 'V';
    col = placer_fixe1(l2, col, (int32_t)rpm_x10, 6u);
    col++;                                      /* espace                      */
    l2[col++] = 'P';
    l2[col] = (v->plafond_pct >= 100u) ? 'X'
            : (char)('0' + (v->plafond_pct / 10u) % 10u);
}

/* PAGE_TRAJET (E16) : "S2/4 D 012.5/105" et "R250 V245.3 +02%" ;
 * hors du mode AUTONOME : tirets à la place de la consigne et de l'erreur  */
static void ligne_trajet(const etat_vehicule_t *v, char l1[17], char l2[17])
{
    uint32_t d = v->dist_x10;
    uint32_t rpm_x10 = (uint32_t)(((uint64_t)v->vitesse_rpm_q16 * 10u + 32768u) >> 16);
    bool aut = (v->mode == MODE_AUTONOME);

    l1[0] = 'S';
    l1[1] = (char)('0' + (aut ? v->segment : 0u) % 10u);
    l1[2] = '/';
    l1[3] = (char)('0' + TRAJET_REF_N % 10u);
    l1[5] = 'D';
    (void)placer_n(l1, 7u, (d / 10u) % 1000u, 3u);
    l1[10] = '.';
    l1[11] = (char)('0' + d % 10u);
    l1[12] = '/';
    (void)placer_n(l1, 13u, TABLEAU_TRAJET_TOURS, 3u);

    l2[0] = 'R';
    l2[5] = 'V';
    (void)placer_fixe1(l2, 6u, (int32_t)rpm_x10, 5u);
    l2[15] = '%';
    if (aut && v->consigne_rpm != 0u) {
        int32_t c = (int32_t)v->consigne_rpm;
        int32_t err = ((int32_t)rpm_x10 - c * 10) * 10 / c;   /* % (x10/10) */
        if (err > 99)  err = 99;
        if (err < -99) err = -99;
        (void)placer_n(l2, 1u, v->consigne_rpm % 1000u, 3u);
        l2[12] = (err < 0) ? '-' : '+';
        (void)placer_n(l2, 13u, (uint32_t)(err < 0 ? -err : err), 2u);
    } else {
        (void)placer(l2, 1u, "---");
        (void)placer(l2, 12u, "---");
    }
}

void tableau_formater(const etat_vehicule_t *v, const env_mesure_t *m,
                      uint32_t page, char l1[17], char l2[17])
{
    ligne_vide(l1);
    ligne_vide(l2);

    if (page == PAGE_CAPTEURS) {
        /* "T 23.4C  H 45.2%" / "P1003.2hPa A24.1" */
        l1[0] = 'T'; l1[6] = 'C'; l1[9] = 'H'; l1[15] = '%';
        (void)placer(l2, 0u, "P");
        (void)placer(l2, 7u, "hPa A");
        if (m->valide) {
            (void)placer_fixe1(l1, 1u, m->t_c10, 5u);
            (void)placer_fixe1(l1, 10u, (int32_t)m->h_x10, 5u);
            (void)placer_fixe1(l2, 1u, (int32_t)m->p_hpa_x10, 6u);
        } else {
            (void)placer(l1, 1u, " --.-");
            (void)placer(l1, 10u, " --.-");
            (void)placer(l2, 1u, " ---.-");
        }
        (void)placer_fixe1(l2, 12u, m->ta_c10, 4u);
        return;
    }
    if (page == PAGE_TRAJET) {
        ligne_trajet(v, l1, l2);
        return;
    }
    if (page == PAGE_FILE) {                    /* débordement de la file (E14) */
        (void)placer(l1, 0u, "FILE");
    } else if (page == PAGE_VERROU) {
        (void)placer(l1, 0u, "VERROU");
    } else {
        ligne_conduite_1(v, l1);
    }
    ligne_conduite_2(v, l2);
}

uint8_t tableau_del(const etat_vehicule_t *v)
{
    uint8_t d = 0u;
    if (v->drapeaux & DRAPEAU_LIMITATION) d |= DEL_Y1;
    if (v->mode == MODE_AUTONOME)         d |= DEL_Y2;
    if (v->drapeaux & DRAPEAU_TOUCH)      d |= DEL_Y3;
    if (v->drapeaux & DRAPEAU_FIN)        d |= DEL_Y4;
    if (v->drapeaux & DRAPEAU_FEU)        d |= DEL_R1;
    if (v->drapeaux & DRAPEAU_OBSTACLE)   d |= DEL_R2;
    if (v->drapeaux & DRAPEAU_DEFAUT)     d |= DEL_R3;
    if (v->etat == ETAT_ARRET_URGENCE)    d |= DEL_R4;
    return d;
}
