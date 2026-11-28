/* ---------------------------------------------------------------------------
 * i2c.c — pilote I2C2 maître au niveau des registres (CMSIS, sans HAL)
 *         (CEG 3536, laboratoire 4, E1) — COMPLÉTÉ (Groupe 15)
 *
 * Séquence (RM0438, section I2C ; énoncé 4.7) :
 *   1. horloges GPIOF (AHB2) et I2C2 (APB1) ; PF0 et PF1 en fonction
 *      alternative AF4, drain ouvert                                  [FOURNI]
 *   2. horloge noyau = PCLK1 = 4 MHz (RCC_CCIPR1.I2C2SEL = 00)        [FOURNI]
 *   3. I2C2 désactivé (CR1.PE = 0), TIMINGR pour 100 kHz, puis CR1 |= PE.
 *      À 4 MHz : PRESC = 0 (pas de 250 ns), SCLL = 0x13 (5 µs), SCLH = 0x0F
 *      (4 µs), SDADEL = 2, SCLDEL = 4. Calcul à refaire et à justifier.
 * Écriture de n octets :
 *   CR2 = (adr7 << 1) | (n << I2C_CR2_NBYTES_Pos) | I2C_CR2_AUTOEND | I2C_CR2_START
 *   (RD_WRN = 0) ; pour chaque octet : attendre ISR.TXIS (ou NACKF), écrire
 *   TXDR ; attendre ISR.STOPF ; ICR = STOPCF.
 * Lecture de n octets : même séquence avec I2C_CR2_RD_WRN ; attendre ISR.RXNE,
 *   lire RXDR.
 * Écriture puis lecture : première phase SANS AUTOEND, attendre ISR.TC, puis
 *   nouveau START en lecture AVEC AUTOEND (redémarrage, pas d'arrêt entre les
 *   deux phases).
 * Erreurs : NACKF -> ICR = NACKCF, attendre STOPF, ICR = STOPCF, I2C_NACK ;
 *   BERR ou ARLO -> ICR = BERRCF | ARLOCF, I2C_BUS ; échéance -> I2C_DELAI.
 *   Après une échéance, remettre le périphérique dans un état connu
 *   (CR1.PE = 0 puis 1) pour ne jamais laisser le bus occupé.
 * Chaque attente compare ticks_ms à une échéance (I2C_DELAI_MS).
 * Vérification au débogueur : GPIOF->IDR bits 0 et 1 à 1 au repos ; I2C2->ISR
 * après une transaction (TXE = 1, BUSY = 0) ; I2C2->CR2 au moment d'un échec.
 * ------------------------------------------------------------------------- */
#include "stm32l552xx.h"
#include "lab4.h"
#include "i2c.h"

static uint32_t erreurs, transactions;
volatile uint32_t i2c_idr_repos;     /* GPIOF->IDR (bits 0 et 1) avant activation */
volatile uint32_t i2c_cr2_echec;     /* I2C2->CR2 au moment du dernier échec      */
volatile uint32_t i2c_isr_echec;     /* I2C2->ISR au moment du dernier échec      */
volatile uint32_t i2c_reinits;       /* remises à zéro du périphérique (PE 0 -> 1) */
static uint32_t absent_actif, absent_adr, absent_debut, absent_duree;

void i2c_init(void)
{
    /* 1. horloges et broches [FOURNI] */
    RCC->AHB2ENR  |= RCC_AHB2ENR_GPIOFEN;
    RCC->APB1ENR1 |= RCC_APB1ENR1_I2C2EN;
    (void)RCC->APB1ENR1;
    GPIOF->OTYPER |= GPIO_OTYPER_OT0 | GPIO_OTYPER_OT1;            /* drain ouvert */
    GPIOF->PUPDR  &= ~(GPIO_PUPDR_PUPD0 | GPIO_PUPDR_PUPD1);       /* tirage externe */
    GPIOF->AFR[0]  = (GPIOF->AFR[0] & ~(GPIO_AFRL_AFSEL0 | GPIO_AFRL_AFSEL1))
                   | (4u << GPIO_AFRL_AFSEL0_Pos) | (4u << GPIO_AFRL_AFSEL1_Pos);
    GPIOF->MODER   = (GPIOF->MODER & ~(GPIO_MODER_MODE0 | GPIO_MODER_MODE1))
                   | GPIO_MODER_MODE0_1 | GPIO_MODER_MODE1_1;      /* 10 = AF       */

    /* 2. horloge noyau [FOURNI] */
    RCC->CCIPR1 &= ~RCC_CCIPR1_I2C2SEL;                            /* 00 = PCLK1    */

    /* niveaux de SDA et SCL au repos, relevés avant d'activer I2C2 (T1, L4-A) :
     * attendu 0x3 (les deux lignes tirées à 1 par les résistances externes)   */
    i2c_idr_repos = GPIOF->IDR & (GPIO_IDR_ID0 | GPIO_IDR_ID1);

    /* 3. TIMINGR et activation.
     * I2CCLK = PCLK1 = 4 MHz, t = 250 ns ; PRESC = 0 (tPRESC = 250 ns)
     *   SCLL   = 0x13 -> (19 + 1) x 250 ns = 5,0 µs  (>= 4,7 µs, mode standard)
     *   SCLH   = 0x0F -> (15 + 1) x 250 ns = 4,0 µs  (>= 4,0 µs)
     *   SDADEL = 2    ->  2 x 250 ns = 0,5 µs        (tHD;DAT)
     *   SCLDEL = 4    -> (4 + 1) x 250 ns = 1,25 µs  (>= tSU;DAT = 250 ns)
     * Période = 9 µs + synchronisation (~2-3 tI2CCLK par niveau) + montée
     * -> ~10,5 µs, soit ~95 kHz (exigé : 90 à 100 kHz).
     * TIMINGR = PRESC<<28 | SCLDEL<<20 | SDADEL<<16 | SCLH<<8 | SCLL
     *         = 0x00420F13. TIMINGR ne s'écrit que si PE = 0.
     * Mesure sur le banc (20 nov., commande w) : 0x00420F13 donne 84,3 kHz
     * (11,9 µs par bit au lieu de ~10,5) : synchronisation et temps de montée
     * du bus (5 modules) ajoutent ~2,9 µs à la période. Correction : SCLL =
     * 0x11 (4,5 µs comptés) et SCLH = 0x0D (3,5 µs comptés) ; avec la
     * synchronisation et la montée, tLOW >= 4,7 µs et tHIGH >= 4,0 µs (mode
     * standard) sont conservés, période attendue ~10,9 µs, soit ~92 kHz.
     * TIMINGR = 0x00420D11.                                                  */
    I2C2->CR1 = 0u;                            /* PE = 0, filtre analogique actif */
    I2C2->TIMINGR = (0u   << I2C_TIMINGR_PRESC_Pos)
                  | (4u   << I2C_TIMINGR_SCLDEL_Pos)
                  | (2u   << I2C_TIMINGR_SDADEL_Pos)
                  | (0x0Du << I2C_TIMINGR_SCLH_Pos)
                  | (0x11u << I2C_TIMINGR_SCLL_Pos);       /* 0x00420D11 */
    I2C2->CR1 |= I2C_CR1_PE;

    erreurs = transactions = 0u;
    absent_actif = 0u;
}

/* [FOURNI] essai E12 : module simulé absent pendant duree_ms */
void i2c_simuler_absence(uint8_t adr7, uint32_t duree_ms)
{
    absent_adr = adr7;
    absent_debut = ticks_ms;
    absent_duree = duree_ms;
    absent_actif = 1u;
}

static bool absence_simulee(uint8_t adr7)
{
    if (absent_actif && (ticks_ms - absent_debut) >= absent_duree) {
        absent_actif = 0u;
    }
    return absent_actif && adr7 == absent_adr;
}

/* [FOURNI] toute opération en échec passe par ici */
static i2c_statut_t echec(i2c_statut_t statut)
{
    erreurs++;
    return statut;
}

/* ---- attentes bornées et traitement des erreurs ------------------------ */

/* remet I2C2 dans un état connu sans toucher à la configuration : PE = 0
 * (au moins trois cycles d'APB, RM0438), puis PE = 1. Libère le bus.        */
static void reinit(void)
{
    I2C2->CR1 &= ~I2C_CR1_PE;
    for (uint32_t i = 0u; i < 4u; i++) {
        (void)I2C2->CR1;                          /* relectures : >= 3 cycles   */
    }
    I2C2->CR1 |= I2C_CR1_PE;
    i2c_reinits++;
}

/* attend que l'un des bits de masque soit à 1 dans ISR. Une erreur de bus,
 * une perte d'arbitrage ou une absence d'acquittement interrompent
 * l'attente ; l'échéance est de I2C_DELAI_MS (ticks_ms, compté par SysTick). */
static i2c_statut_t attendre(uint32_t masque)
{
    uint32_t t0 = ticks_ms;
    for (;;) {
        uint32_t isr = I2C2->ISR;
        if (isr & (I2C_ISR_BERR | I2C_ISR_ARLO)) { return I2C_BUS; }
        if (isr & I2C_ISR_NACKF)                 { return I2C_NACK; }
        if (isr & masque)                        { return I2C_OK; }
        if ((ticks_ms - t0) > I2C_DELAI_MS)      { return I2C_DELAI; }
    }
}

/* attente simple d'un bit, sans test d'erreur (utilisée après un NACK) */
static bool attendre_bit(uint32_t masque)
{
    uint32_t t0 = ticks_ms;
    while ((I2C2->ISR & masque) == 0u) {
        if ((ticks_ms - t0) > I2C_DELAI_MS) {
            return false;
        }
    }
    return true;
}

static bool attendre_bit_zero(void)
{
    uint32_t t0 = ticks_ms;
    while (I2C2->ISR & I2C_ISR_BUSY) {
        if ((ticks_ms - t0) > I2C_DELAI_MS) {
            return false;
        }
    }
    return true;
}

/* avant un START : le bus doit être libre (BUSY = 0) ; sinon, remise à zéro */
static void bus_libre(void)
{
    if ((I2C2->ISR & I2C_ISR_BUSY) && !attendre_bit_zero()) {
        reinit();
    }
    I2C2->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF;  /* drapeaux d'une opération précédente */
}

/* fin de toute opération : OK -> efface STOPF ; erreur -> efface, libère le
 * bus et compte l'erreur. Le bus n'est jamais laissé occupé.                */
static i2c_statut_t terminer(i2c_statut_t st)
{
    if (st == I2C_OK) {
        I2C2->ICR = I2C_ICR_STOPCF;
        return I2C_OK;
    }
    i2c_cr2_echec = I2C2->CR2;
    i2c_isr_echec = I2C2->ISR;
    if (st == I2C_NACK) {
        /* après un NACK, le maître émet lui-même la condition d'arrêt */
        I2C2->ICR = I2C_ICR_NACKCF;
        if (attendre_bit(I2C_ISR_STOPF)) {
            I2C2->ICR = I2C_ICR_STOPCF;
        } else {
            reinit();
        }
    } else {                                      /* I2C_BUS ou I2C_DELAI       */
        I2C2->ICR = I2C_ICR_BERRCF | I2C_ICR_ARLOCF | I2C_ICR_NACKCF | I2C_ICR_STOPCF;
        reinit();
    }
    return echec(st);
}

i2c_statut_t i2c_ecrire(uint8_t adr7, const uint8_t *d, uint32_t n)
{
    transactions++;
    if (absence_simulee(adr7)) {
        return echec(I2C_NACK);
    }
    if (n > 255u) {
        return echec(I2C_BUS);                    /* NBYTES sur 8 bits          */
    }
    bus_libre();
    I2C2->CR2 = ((uint32_t)adr7 << 1) | (n << I2C_CR2_NBYTES_Pos)
              | I2C_CR2_AUTOEND | I2C_CR2_START;  /* RD_WRN = 0 : écriture      */
    for (uint32_t i = 0u; i < n; i++) {
        i2c_statut_t st = attendre(I2C_ISR_TXIS);
        if (st != I2C_OK) {
            return terminer(st);
        }
        I2C2->TXDR = d[i];
    }
    /* n = 0 : adresse seule, arrêt automatique après l'acquittement */
    return terminer(attendre(I2C_ISR_STOPF));
}

i2c_statut_t i2c_lire(uint8_t adr7, uint8_t *d, uint32_t n)
{
    transactions++;
    if (absence_simulee(adr7)) {
        return echec(I2C_NACK);
    }
    if (n == 0u || n > 255u) {
        return echec(I2C_BUS);
    }
    bus_libre();
    I2C2->CR2 = ((uint32_t)adr7 << 1) | I2C_CR2_RD_WRN | (n << I2C_CR2_NBYTES_Pos)
              | I2C_CR2_AUTOEND | I2C_CR2_START;
    for (uint32_t i = 0u; i < n; i++) {
        i2c_statut_t st = attendre(I2C_ISR_RXNE);
        if (st != I2C_OK) {
            return terminer(st);
        }
        d[i] = (uint8_t)I2C2->RXDR;
    }
    return terminer(attendre(I2C_ISR_STOPF));
}

i2c_statut_t i2c_ecrire_lire(uint8_t adr7, const uint8_t *e, uint32_t ne,
                             uint8_t *l, uint32_t nl)
{
    transactions++;
    if (absence_simulee(adr7)) {
        return echec(I2C_NACK);
    }
    if (ne == 0u || ne > 255u || nl == 0u || nl > 255u) {
        return echec(I2C_BUS);
    }
    bus_libre();
    /* phase 1 : écriture SANS AUTOEND (pas d'arrêt à la fin) */
    I2C2->CR2 = ((uint32_t)adr7 << 1) | (ne << I2C_CR2_NBYTES_Pos) | I2C_CR2_START;
    for (uint32_t i = 0u; i < ne; i++) {
        i2c_statut_t st = attendre(I2C_ISR_TXIS);
        if (st != I2C_OK) {
            return terminer(st);
        }
        I2C2->TXDR = e[i];
    }
    i2c_statut_t st = attendre(I2C_ISR_TC);       /* transfert complet, SCL tenu bas */
    if (st != I2C_OK) {
        return terminer(st);
    }
    /* phase 2 : redémarrage (START répété) en lecture, AVEC AUTOEND */
    I2C2->CR2 = ((uint32_t)adr7 << 1) | I2C_CR2_RD_WRN | (nl << I2C_CR2_NBYTES_Pos)
              | I2C_CR2_AUTOEND | I2C_CR2_START;
    for (uint32_t i = 0u; i < nl; i++) {
        st = attendre(I2C_ISR_RXNE);
        if (st != I2C_OK) {
            return terminer(st);
        }
        l[i] = (uint8_t)I2C2->RXDR;
    }
    return terminer(attendre(I2C_ISR_STOPF));
}

/* [FOURNI] balayage : une écriture de zéro octet par adresse. Les NACK du
 * balayage ne sont pas des erreurs : les compteurs sont restaurés.           */
uint32_t i2c_scan(uint8_t *adresses, uint32_t max)
{
    uint32_t trouvees = 0u;
    uint32_t e = erreurs, t = transactions;

    for (uint8_t a = 0x08u; a <= 0x77u; a++) {
        if (i2c_ecrire(a, (const uint8_t *)0, 0u) == I2C_OK) {
            if (trouvees < max) {
                adresses[trouvees] = a;
            }
            trouvees++;
        }
    }
    erreurs = e;
    transactions = t;
    return trouvees;
}

uint32_t i2c_erreurs(void)      { return erreurs; }
uint32_t i2c_transactions(void) { return transactions; }
