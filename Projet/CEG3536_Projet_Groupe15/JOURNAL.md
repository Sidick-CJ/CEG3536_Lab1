# JOURNAL.md — Journal d'équipe, CEG 3536, projet final (automne 2026)

Équipe : Groupe 15 — Sidick Diomande, Amr Ben Reguiga, Chandish Reebye — Section : A01 — Dépôt Git : https://github.com/Sidick-CJ/CEG3536_Lab1 (dossier `Projet/`)
— Variante L4-A attribuée : `<à compléter : valeur Brightspace>` — Journal du laboratoire 3 : `JOURNAL_Lab3.md`

# Partie I

## Partie I — Rôles et rotation

| Séance | Réalise | Valide | Pilote I²C écrit par chacun | Pilote SPI ou routine assembleur de chacun |
|---|---|---|---|---|
| Séance 1 | | | | |
| Entre les séances | | | | |
| Séance 2 | | | | |

## Partie I — Calculs préalables

| Grandeur | Formule | Valeur | Vérifiée par |
|---|---|---|---|
| Pas de l'horloge I²C | (PRESC + 1) / 4 MHz | 250 ns (PRESC = 0) | T1 |
| SCL bas / SCL haut | (SCLL + 1) × pas / (SCLH + 1) × pas | 0x00420F13 : 5,0 / 4,0 µs ; retenu 0x00420D11 : 4,5 / 3,5 µs comptés | T1 |
| Fréquence SCL (avec les délais de synchronisation) | 18 bits / (durée écriture 2 octets − durée écriture 0 octet), DWT | 84,3 kHz avec 0x00420F13 (hors exigence) ; **92,1 kHz** avec 0x00420D11 | T1 |
| `TIMINGR` retenu | | **0x00420D11** (vue SFR, 20 nov.) | T1 |
| Durée d'une écriture de deux octets de données | 27 bits / fréquence SCL | 375 µs puis 347 µs mesurés (logiciel -O0 compris) | T1 (DWT) |
| Débit SPI | PCLK2 / 2^(BR + 1) | 4 MHz / 4 = 1 MHz (BR = 001) | T7 |
| Pire cas de réécriture du LCD | 32 caractères × (position + caractère) × 1 tick | | T3 |
| Transactions I²C par seconde au repos | | | T10 |

## Partie I — Relevés des modules

| Module | Relevé | Valeur | Preuve (fichier) |
|---|---|---|---|
| Bus I²C | Adresses trouvées par `i2c_scan` | `I,5,2D,38,39,3E,5A*09` (exactement les cinq attendues) | |
| Bus I²C | `GPIOF->IDR` bits 0 et 1 au repos ; `I2C2->ISR` après une transaction | `i2c_idr_repos` = 3 ; BUSY = 0 après un NACK (commande `w`) | |
| Extenseur des DEL | Octet écrit pour allumer Y1 seule ; R4 seule | | |
| Extenseur des commutateurs | Octet lu au repos ; SW1 enfoncé ; SW8 enfoncé | | |
| LCD | Octets de commande confirmés (fonction, allumage, effacement, mode) | | |
| Rétroéclairage | Registres rouge / vert / bleu confirmés | | |
| TouchPad | Front actif de THI ; `0x5E` relu après `tp_init` ; deux seuils relus | | |
| Capteur environnemental | Identifiant lu ; page utilisée pour chaque registre | 0x61 (97) ; 0xD0 et coefficients en page 0, 0x1D à 0x26 et 0x72 / 0x74 en page 1 | |
| Capteur environnemental | Température / humidité / pression au repos ; écart avec le capteur analogique | 25,9 °C / 31,5 % / 987,2 hPa ; analogique 27,3 °C (écart 1,4 °C) ; souffle : 32,2 → 48,1 % | |
| PIR | Durée du niveau haut ; `pir_t_ms` de deux fronts successifs | | |

Table des touches (électrode → touche), relevée au débogueur :

| Électrode | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Touche | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | Fn (marquée « Shift ») | Next/Back |

## Partie I — Essais hôte (E11)

| Plateforme | Compilateur et version | `test_evq` (réussis / échecs) | `test_tableau` (réussis / échecs) | Date et validation Git |
|---|---|---|---|---|
| Windows | | | | |
| Linux | | | | |
| STM32 (cible) | arm-none-eabi-gcc | commande `q` : | commande `f` : | |

Cas ajoutés à `tableau_test.c` (au-delà des 6 fournis) :

| Cas | Description | Résultat |
|---|---|---|
| 7 | | |

## Partie I — Banc de `trame_xor8` (T9)

| Cas | Attendu | Obtenu | Verdict |
|---|---|---|---|
| Chaîne vide | 0x00 | 0x00 | conforme (`X,echecs=0`, 20 et 27 nov.) |
| « A » | 0x41 | 0x41 | conforme (`X,echecs=0`, 20 et 27 nov.) |
| « T,0 » | 0x48 | 0x48 | conforme (`X,echecs=0`, 20 et 27 nov.) |
| « 123456789 » | 0x31 | 0x31 | conforme (`X,echecs=0`, 20 et 27 nov.) |
| Octets 0x00 à 0xFF | 0x00 | 0x00 | conforme (`X,echecs=0`, 20 et 27 nov.) |

## Partie I — Journal des séances

### Séance 1 — 20 novembre 2026 — réalise : `<nom>` / valide : `<nom>`
- Objectifs : bus I²C et balayage (E1, T1), banc de `trame_xor8` (T9).
- Fait : `somme.s` (trame_xor8), `i2c.c` (trois opérations bornées, erreurs comptées, remise à zéro de I2C2 après une erreur), ligne `I,…`, commandes `x`, `i`, `w`.
- Décisions : mesure du débit par différence entre une écriture de 2 octets et une écriture de 0 octet (le temps logiciel s'annule).
- Difficultés et solutions : débit mesuré à 84,3 kHz avec TIMINGR = 0x00420F13 (hors exigence 90 à 100 kHz) ; SCLL = 0x11 et SCLH = 0x0D → 92,1 kHz. Fichier ouvert dans CubeIDE qui écrasait la version modifiée : fermer les onglets avant Refresh.
- Mesures : 5 adresses ; 92,1 kHz ; NACK compté, BUSY = 0 ensuite ; `X,echecs=0`.
- Validations Git : `<à compléter>`

### Entre les séances — travail sur hôte
- Fait (tableau.c, test_tableau, fsm.c, lecture de l4a_defaut.c) :
- Validations Git :

### Séance 2 — 27 novembre 2026 — réalise : `<nom>` / valide : `<nom>`
- Objectifs : démonstration intermédiaire.
- Fait : extenseurs et anti-rebond (T2 : chenillard, une ligne `E,…,10,n` par appui) ; LCD et rétroéclairage (T3 partiel) ; TouchPad et machine à états étendue (mode, cause, plafond, priorités) ; PIR en assembleur (EXTI9 et EXTI6) ; SPI et capteur environnemental ; trame étendue avec `*HH`.
- Démonstration intermédiaire : **T1, T5, T6, T7 et T8 validés** devant l'assistant.
- Difficultés et solutions : nouvelle station (carte non alimentée, port COM9) ; ticks perdus par la boucle principale (tableau de bord et trame formatés sur des ticks à part sans transaction I²C, `telem.c` et `tableau.c` en -O2) ; 1 tick perdu toutes les 10 à 20 s environ, tours de boucle de 1,5 à 1,75 ms au pire (commande `p`) — explication et pistes dans le rapport.
- Mesures : `J,tp_init=1` ; plafond 50, 90, 100 % (T5) ; délai PIR → CCR1 = 0 dans la ligne `E,…,9,<délai>` (T6) ; capteur : voir les relevés (T7).
- Validations Git : `<à compléter>`

## Partie I — Composante L4-A : diagnostic d'un défaut TouchPad/I²C

Variante : `<n>` — validation Git de la version défectueuse : — de la version corrigée :

1. Symptôme (attendu, observé, conditions de reproduction) :

2. Hypothèses, classées avant toute mesure :

| Rang | Hypothèse | Niveau (lignes et broches / adressage et protocole / configuration du composant / interruption et garde) | Ce qu'on observerait si elle était vraie |
|---|---|---|---|
| 1 | | | |
| 2 | | | |
| 3 | | | |

3. Mesures :

| Hypothèse visée | Mesure (registre, balayage, relecture, compteur) | Résultat | Preuve (fichier) |
|---|---|---|---|
| | | | |

4. Essai discriminant — prédiction écrite **avant** l'essai (date et heure) :

   Résultat de l'essai :

5. Interprétation (hypothèses écartées, hypothèse retenue, pourquoi) :

6. Correction et non-régression (les 12 touches, la garde Touch En) :

7. Conclusion et limites (ce qui est démontré, ce qui est supposé, ce qui reste à vérifier) :

## Partie I — Table des états et des priorités (en vue du jalon J3)

| État | Événement (par priorité décroissante) | Condition | État suivant | Sorties (moteur, DEL, avertisseur, LCD) |
|---|---|---|---|---|
| ARRÊT | | | | |
| MARCHE_AVANT | | | | |
| MARCHE_ARRIÈRE | | | | |
| ARRÊT_URGENCE | | | | |
| ARRÊT_ÉVÉNEMENT | | | | |

Priorités des interruptions (valeur, justification) : E-Stop — encodeur — SysTick — PIR — THI —

## Partie I — Tableau des essais (T1 à T10)

| Essai | Date | Résultat observé | Verdict | Preuve (fichier) |
|---|---|---|---|---|
| T1 Bus I²C et balayage | | | | |
| T2 Extenseurs | | | | |
| T3 LCD et rétroéclairage | | | | |
| T4 TouchPad et garde | | | | |
| T5 Commandes du TouchPad | | | | |
| T6 PIR | | | | |
| T7 Capteur environnemental | | | | |
| T8 Événements et priorités | | | | |
| T9 Télémétrie contrôlée | | | | |
| T10 Robustesse et non-régression | | | | |

# Partie II

## Partie II — Rôles et rotation

| Période | Réalise | Valide | Module sans matériel de chacun | Routine assembleur ou intégration de chacun |
|---|---|---|---|---|
| Entre les séances 1 et 2 (prise en main de l'outil) | | | | |
| Séance 2 (24 / 27 nov.) | | | | |
| Jalon J3 (27 nov.) | | | | |
| Entre les séances 2 et 3 | | | | |
| Séance 3 (1er / 4 déc.) | | | | |
| Démonstration finale (4 / 8 déc.) | | | | |

## Partie II — Calculs préalables

| Grandeur | Formule | Valeur | Vérifiée par |
|---|---|---|---|
| Fronts par fenêtre à 100 tr/min | 100 × 748 / 600 | | T14 |
| Résolution de la vitesse à 100 tr/min | 1 front / fronts par fenêtre | | T14 |
| Constante Q16.16 de la fenêtre de 100 ms | 600 × 65 536 / 748, arrondie | | banc du lab. 3 |
| Fronts du trajet de référence | 105 × 748 | | T13 |
| Durée prévue du trajet de référence | somme des tours / (tr/min / 60) | | T13 |
| Commande initiale du régulateur à 150 tr/min | 150 × 100 / 340 | | T14 |
| Durée de masquage admise | 200 cycles / 4 MHz | | T11 |
| Occupation de la file au pire cas prévu | | | T11 |

## Partie II — Automate (L5-B)

| Date | Version de la table (somme) | Résultat du vérificateur | Erreurs et contre-exemples | Correction |
|---|---|---|---|---|
| 27 nov. | `automate_fautif.json` (51CA3CB4) | ECHEC, 1 erreur | I2 : `ARRET_EVENEMENT --DEMARRER_MANUEL--> MANUEL` | DEMARRER_MANUEL sans effet en ARRET_EVENEMENT |
| 27 nov. | `automate.json` (1EF12764) | **OK — 0 erreur, 0 avis** ; 7 états accessibles ; 77 couples | — | — |

Détail (spécification, hypothèses, invariants, commandes) : `hote/automate/J3_LISEZMOI.md`.

Invariants imposés et ajoutés par l'équipe :

| Invariant | Type | Pourquoi | Résultat |
|---|---|---|---|
| | | | |

Version fautive conservée : fichier `hote/automate/automate_fautif.json`, rapport `rapport_verificateur_fautif.txt`, contre-exemple :

```
contre-exemple : INIT --INIT_OK--> PRET --DEMARRER_MANUEL--> MANUEL --THERMIQUE--> ARRET_EVENEMENT --DEMARRER_MANUEL--> MANUEL
suite d'entrees : INIT_OK DEMARRER_MANUEL THERMIQUE DEMARRER_MANUEL
```

Correspondance entre les événements de la file et les entrées du modèle
(traduction faite dans `fsm.c`) :

| Événement, garde | Entrée du modèle |
|---|---|
| | |

Comparaison des traces (au moins trois séquences) :

| Séquence | Pas | Hôte Windows | Hôte Linux | Cible (commande `g`) |
|---|---|---|---|---|
| sequence1.txt (MANUEL, obstacle, acquittement) | 9 | à faire | identiques (10 lignes), GCC 13.3 | à faire (séance 3) |
| sequence2.txt (AUTONOME, feu, priorités, fin) | 10 | à faire | identiques (11 lignes) | à faire |
| sequence3.txt (E-Stop, défauts, démarrage en défaut) | 12 | à faire | identiques (13 lignes) | à faire |

## Partie II — File d'événements et sections critiques (L5-A)

| Question | Réponse de l'équipe | Preuve |
|---|---|---|
| Producteurs (gestionnaires) et consommateur | | |
| Instructions placées dans la section critique | | |
| Politique de débordement retenue, et pourquoi | | |
| Mécanisme de garantie pour E-Stop et défaut | | |
| `crit_autotest` (commande `c`) : cas réussis | | |
| `crit_max_cycles` relevé (repos, scénario S3, rafale) | | |
| `evq_max` relevé (repos, scénario S3, rafale) | | |
| Rafale `e` : événements acceptés, refusés, consommés | | |
| Délai de E-Stop pendant une rafale | | |

## Partie II — Réglage du régulateur

Consigner chaque essai, y compris ceux qui échouent : c'est la justification
des gains retenus.

| Essai | Kp (Q8) | Ki (Q8) | Consigne (tr/min) | Vitesse à 2 s | Erreur (%) | Dépassement | Observation |
|---|---|---|---|---|---|---|---|
| 1 | 26 | 26 | | | | | |
| | | | | | | | |

Gains retenus : Kp = `…`, Ki = `…` — raison :

## Partie II — Relevés de la partie II

| Essai | Relevé | Valeur | Preuve (fichier) |
|---|---|---|---|
| T13 | Distance aux changements de segment (20, 60, 75) et à la fin (105) | | |
| T13 | Reprise après un arrêt au feu rouge : distance avant / après | | |
| T14 | Erreur 2 s après chaque changement de consigne (quatre segments) | | |
| T14 | Plafond abaissé pendant S2 : commande et vitesse | | |
| T15 | Délai entre la commande `s` et l'état DÉFAUT | | |
| T15 | Délai entre la commande `n` et l'état DÉFAUT | | |
| T16 | Limitation à 42,0 °C ; arrêt à 52,0 °C ; sortie à 25,0 °C | | |
| T18 | Initialisation : durée de INIT, ressources vérifiées | | |
| T18 | Démarrage avec un module absent (commande `d`) | | |

## Partie II — Portage (L5-C)

| | Windows x86-64 | Linux x86-64 | STM32 |
|---|---|---|---|
| Compilateur et version | | | |
| Options | | | |
| Tailles : `int`, `long`, pointeur, `size_t` | | | |
| Fichiers remplacés (couche d'adaptation) | | | |
| `test_evq` / `test_tableau` | | | |
| `test_trajet` / `test_regul` / `test_surv` | | | |
| `test_automate` (traces) | | | |
| Rejeu de la trace du scénario `…` | | | |
| Rejeu de la trace du scénario `…` | | | |

Différences observées et explication :

## Partie II — Décision collective et désaccord (L5-D)

Décision technique prise en équipe :

| Élément | Contenu |
|---|---|
| Question à trancher | |
| Options envisagées | |
| Critères | |
| Choix et raison | |
| Résultat observé après coup | |

Désaccord (réel, ou scénario de `dossier/scenario_desaccord.md`) :

| Élément | Contenu |
|---|---|
| Objet du désaccord | |
| Position de chacun | |
| Démarche suivie | |
| Issue | |

## Partie II — Séances

### Séance 2 — date : `…`

- Objectifs :
- Réalisé :
- Problèmes rencontrés, hypothèses, essais :
- Validations Git (auteur, identifiant, objet) :
- À faire avant la séance 3 :

### Entre les séances 2 et 3

- Réalisé :
- Validations Git :

### Séance 3 — date : `…`

- Objectifs :
- Réalisé :
- Problèmes rencontrés, hypothèses, essais :
- Validations Git :
- À faire avant la démonstration finale :

### Démonstration finale — date : `…`

- Scénarios S1 à S5 : résultat de chacun
- Questions posées et réponses à approfondir dans le rapport :

## Vidéo de présentation (énoncé, section 7.2)

Durée visée : 7 à 10 minutes. Filmer les scénarios dès qu'ils fonctionnent, sans attendre la veille de la remise.

| Séquence | Durée prévue | Qui parle | Ce qui est montré (véhicule, afficheur, télémétrie, code) | Tournée le |
|---|---|---|---|---|
| Présentation de l'équipe, du véhicule et de l'architecture | 1 min | | | |
| Démonstration : conduite manuelle, trajet autonome, arrêt et reprise, E-Stop, défaut injecté | 4 min | | | |
| Explication technique du membre A : `…` | 1 min 30 | | | |
| Explication technique du membre B : `…` | 1 min 30 | | | |
| Bilan : limites, ce qui serait fait autrement | 1 min | | | |

Durée finale : `…` — fichier ou lien : `…` — outils de montage : `…`

## Sources et outils

| Source ou outil | Usage |
|---|---|
| Compléments du laboratoire 4 et du projet | |
| Outil `automate.py` | |
| Corrigé du laboratoire 3 (le cas échéant) | |
| Fiches techniques, manuel | |
| Outils d'IA générative (outil, version, usage) ou « aucun usage » | |
