/* ---------------------------------------------------------------------------
 * exti_l4.s — interruptions du PIR et du TouchPad
 *             (CEG 3536, laboratoire 4, E6 et E4) — COMPLÉTÉ (Groupe 15)
 *
 * Routines exportées : exti_l4_init, EXTI9_IRQHandler, EXTI6_IRQHandler
 * (les DEUX gestionnaires sont écrits en assembleur)
 * Variables (.bss)    : pir_flag, pir_t_ms, thi_flag
 *
 * Règle du laboratoire : un gestionnaire lève un drapeau et mémorise un
 * horodatage, rien d'autre. Aucun accès au bus I2C ni au moteur ici ; seul
 * le gestionnaire E-Stop (estop.s) agit sur la propulsion.
 *
 * Au moins un des deux gestionnaires est écrit en assembleur (E10) :
 *   - EXTI9_IRQHandler (PIR, PB9) : squelette ci-dessous ;
 *   - EXTI6_IRQHandler (THI, PB6) : à écrire ici, sur le même modèle, ou en C
 *     dans touchpad.c (void EXTI6_IRQHandler(void)). Ne pas le définir deux
 *     fois. Tant qu'il n'existe pas, laisser la ligne 6 masquée (IMR1).
 * ------------------------------------------------------------------------- */
#include "registres.inc"
#include "registres_lab2.inc"
#include "registres_lab4.inc"

    .syntax unified
    .cpu    cortex-m33
    .thumb

    .bss
    .align  2
    .global pir_flag
pir_flag:       .space  4           /* 1 = mouvement détecté, à consommer par main */
    .global pir_t_ms
pir_t_ms:       .space  4           /* ticks_ms du dernier front retenu            */
    .global thi_flag
thi_flag:       .space  4           /* 1 = demande du TouchPad, à consommer        */
pir_retenu:     .space  4           /* 1 dès qu'un front PIR a été retenu (filtre) */

    .text
    .align  2

/* void exti_l4_init(void)
 * Configure PB9 (PIR) comme source de EXTI9 et PB6 (THI) comme source de
 * EXTI6. À appeler après gpio_init (horloge de GPIOB déjà active) et avant
 * la boucle principale. Modèle : estop_init (estop.s).
 *   1. PB9 et PB6 en entrée : champs MODER9 et MODER6 = 00 (GPIOB_BASE).
 *   2. EXTI_EXTICR3 : champ EXTI9 = EXTICR_PORT_B ;
 *      EXTI_EXTICR2 : champ EXTI6 = EXTICR_PORT_B.
 *   3. PIR : front montant (RTSR1 |= EXTI_LIGNE9, FTSR1 &= ~EXTI_LIGNE9).
 *      THI : front selon THI_FRONT_MONTANT (registres_lab4.inc), à relever.
 *   4. Requêtes en attente effacées (RPR1 et FPR1, écriture d'un 1).
 *   5. EXTI_IMR1 |= EXTI_LIGNE9 (et EXTI_LIGNE6 quand son gestionnaire existe).
 *   6. NVIC : priorités PRIO_PIR et PRIO_THI (octets NVIC_IPR_BASE + IRQn),
 *      puis NVIC_ISER0, bits EXTI9_IRQn et EXTI6_IRQn.
 * Registres modifiés : r0-r3 (routine feuille).                             */
    .global exti_l4_init
    .type   exti_l4_init, %function
exti_l4_init:
    /* 1. PB9 et PB6 en entrée (MODER = 00) */
    ldr     r0, =GPIOB_BASE
    ldr     r1, [r0, #GPIO_MODER]
    bic     r1, r1, #(3 << (2 * PIR_PIN))
    bic     r1, r1, #(3 << (2 * THI_PIN))
    str     r1, [r0, #GPIO_MODER]

    ldr     r0, =EXTI_BASE
    /* 2. sources : EXTI9 <- port B (EXTICR3), EXTI6 <- port B (EXTICR2) */
    ldr     r1, [r0, #EXTI_EXTICR3]
    bic     r1, r1, #(0xFF << EXTICR3_EXTI9_POS)
    orr     r1, r1, #(EXTICR_PORT_B << EXTICR3_EXTI9_POS)
    str     r1, [r0, #EXTI_EXTICR3]
    ldr     r1, [r0, #EXTI_EXTICR2]
    bic     r1, r1, #(0xFF << EXTICR2_EXTI6_POS)
    orr     r1, r1, #(EXTICR_PORT_B << EXTICR2_EXTI6_POS)
    str     r1, [r0, #EXTI_EXTICR2]

    /* 3. fronts : PIR montant seulement ; THI selon THI_FRONT_MONTANT
     *    (sortie IRQ du contrôleur tactile active au niveau bas : descendant) */
    ldr     r1, [r0, #EXTI_RTSR1]
    orr     r1, r1, #EXTI_LIGNE9
    .if THI_FRONT_MONTANT
    orr     r1, r1, #EXTI_LIGNE6
    .else
    bic     r1, r1, #EXTI_LIGNE6
    .endif
    str     r1, [r0, #EXTI_RTSR1]
    ldr     r1, [r0, #EXTI_FTSR1]
    bic     r1, r1, #EXTI_LIGNE9
    .if THI_FRONT_MONTANT
    bic     r1, r1, #EXTI_LIGNE6
    .else
    orr     r1, r1, #EXTI_LIGNE6
    .endif
    str     r1, [r0, #EXTI_FTSR1]

    /* 4. requêtes en attente effacées (écriture d'un 1) */
    mov     r2, #(EXTI_LIGNE9 | EXTI_LIGNE6)
    str     r2, [r0, #EXTI_RPR1]
    str     r2, [r0, #EXTI_FPR1]

    /* 5. démasquage des deux lignes */
    ldr     r1, [r0, #EXTI_IMR1]
    orr     r1, r1, r2
    str     r1, [r0, #EXTI_IMR1]

    /* 6. NVIC : priorités (sous E-Stop = 0 et l'encodeur = 1), puis activation */
    ldr     r0, =NVIC_IPR_BASE
    movs    r1, #(PRIO_PIR << PRIO_POS)
    strb    r1, [r0, #EXTI9_IRQn]
    movs    r1, #(PRIO_THI << PRIO_POS)
    strb    r1, [r0, #EXTI6_IRQn]
    ldr     r0, =NVIC_ISER0
    ldr     r1, =((1 << EXTI9_IRQn) | (1 << EXTI6_IRQn))
    str     r1, [r0]
    bx      lr
    .size   exti_l4_init, .-exti_l4_init

/* void EXTI9_IRQHandler(void)   — vecteur d'interruption EXTI ligne 9 (PIR)
 * Remplace le gestionnaire faible (.weak) du fichier de démarrage.
 *   1. filtrage : si ticks_ms - pir_t_ms < PIR_FILTRE_MS et qu'un front a déjà
 *      été retenu, ignorer ce front (même principe que l'anti-rebond du
 *      laboratoire 1 ; soustraction non signée, correcte au débordement) ;
 *   2. sinon pir_t_ms = ticks_ms et pir_flag = 1 ;
 *   3. dans tous les cas, effacer la requête (RPR1, écriture d'un 1) puis dsb.
 * Routine feuille : seuls r0-r3 sont utilisés (empilés par le matériel).
 * L'étape 3 est fournie : sans elle, le gestionnaire serait rappelé sans fin. */
    .global EXTI9_IRQHandler
    .type   EXTI9_IRQHandler, %function
EXTI9_IRQHandler:
    ldr     r0, =ticks_ms
    ldr     r0, [r0]                    /* r0 = maintenant                   */
    ldr     r1, =pir_retenu
    ldr     r2, [r1]
    cbz     r2, 1f                      /* premier front : toujours retenu   */
    ldr     r3, =pir_t_ms
    ldr     r3, [r3]
    subs    r3, r0, r3                  /* écart non signé (débordement ok)  */
    cmp     r3, #PIR_FILTRE_MS
    blo     2f                          /* < 50 ms : front ignoré            */
1:  movs    r2, #1
    str     r2, [r1]                    /* pir_retenu = 1                    */
    ldr     r3, =pir_t_ms
    str     r0, [r3]                    /* 2. pir_t_ms = ticks_ms            */
    ldr     r3, =pir_flag
    str     r2, [r3]                    /*    pir_flag = 1                   */
2:

    ldr     r0, =EXTI_BASE              /* 3. requête effacée [FOURNI]       */
    mov     r1, #EXTI_LIGNE9
    str     r1, [r0, #EXTI_RPR1]
    str     r1, [r0, #EXTI_FPR1]
    dsb
    bx      lr
    .size   EXTI9_IRQHandler, .-EXTI9_IRQHandler

/* void EXTI6_IRQHandler(void)   — vecteur d'interruption EXTI ligne 6 (THI)
 * Le contrôleur tactile signale un changement d'état des électrodes : le
 * gestionnaire lève thi_flag, la boucle principale lit l'état sur le bus
 * (lecture qui retire la demande du composant), puis efface la requête.
 * Routine feuille : r0-r1.                                                  */
    .global EXTI6_IRQHandler
    .type   EXTI6_IRQHandler, %function
EXTI6_IRQHandler:
    ldr     r0, =thi_flag
    movs    r1, #1
    str     r1, [r0]                    /* thi_flag = 1                      */
    ldr     r0, =EXTI_BASE
    mov     r1, #EXTI_LIGNE6
    str     r1, [r0, #EXTI_RPR1]        /* requête effacée (w1c)             */
    str     r1, [r0, #EXTI_FPR1]
    dsb
    bx      lr
    .size   EXTI6_IRQHandler, .-EXTI6_IRQHandler
