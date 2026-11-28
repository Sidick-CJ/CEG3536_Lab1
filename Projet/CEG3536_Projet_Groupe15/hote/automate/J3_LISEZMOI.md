# Jalon J3 — automate vérifié (Groupe 15)

CEG 3536, projet final, partie II — exigence E15, composante L5-B.
Équipe : Sidick Diomande, Amr Ben Reguiga, Chandish Reebye (section A01).
Outil : `outils/automate.py` 1.0 (fourni, non modifié), Python 3, GCC.

## Contenu du dépôt pour J3

| Fichier | Rôle |
|---|---|
| `automate.json` | Table de transitions du véhicule (version retenue) |
| `rapport_verificateur.txt` | Rapport de `verifier` : **RESULTAT : OK — 0 erreur, 0 avis** (somme 1EF12764) |
| `automate_fautif.json` | Version fautive conservée (contre-exemple, L5-B point 4) |
| `rapport_verificateur_fautif.txt` | Rapport de la version fautive : 1 erreur et son contre-exemple |
| `../../Core/Inc/automate_gen.h`, `../../Core/Src/automate_gen.c` | C généré par l'outil (jamais retouché), compilé sans avertissement sur la cible (`-Wall -Wextra`) |
| `sequence1.txt` à `sequence3.txt` | Trois suites d'entrées d'essai |
| `trace_modele_sN.txt`, `trace_code_hote_sN.txt` | Traces du modèle et du code généré compilé sur hôte (Linux, GCC 13.3, `-Wall -Wextra`) : identiques pour les trois suites |

## Spécification

**États (7) :** INIT, PRET, MANUEL, AUTONOME, ARRET_EVENEMENT, ARRET_URGENCE, DEFAUT. État initial : INIT.

**Entrées (11), par priorité décroissante (énoncé 4.6) :**
ESTOP, DEFAUT, THERMIQUE, OBSTACLE, FEU, FIN, ACQUIT, ARRET_USER, DEMARRER_MANUEL, DEMARRER_AUTONOME, INIT_OK.

**Sorties (automate de Moore) :** moteur, regulation, del_rouge, clignote, son_continu, del_r3, code (message du LCD).

### Table de transitions (« . » = rester)

| État \ entrée | ESTOP | DEFAUT | THERMIQUE | OBSTACLE | FEU | FIN | ACQUIT | ARRET_USER | DEM_MAN | DEM_AUT | INIT_OK |
|---|---|---|---|---|---|---|---|---|---|---|---|
| INIT | ARRET_URGENCE | DEFAUT | . | . | . | . | . | . | . | . | PRET |
| PRET | ARRET_URGENCE | DEFAUT | . | . | . | . | . | . | MANUEL | AUTONOME | . |
| MANUEL | ARRET_URGENCE | DEFAUT | ARRET_EVENEMENT | ARRET_EVENEMENT | . | . | . | PRET | . | . | . |
| AUTONOME | ARRET_URGENCE | DEFAUT | ARRET_EVENEMENT | ARRET_EVENEMENT | ARRET_EVENEMENT | PRET | . | PRET | . | . | . |
| ARRET_EVENEMENT | ARRET_URGENCE | DEFAUT | . | . | . | . | PRET | . | . | . | . |
| ARRET_URGENCE | . | . | . | . | . | . | PRET | . | . | . | . |
| DEFAUT | ARRET_URGENCE | . | . | . | . | . | PRET | . | . | . | . |

## Hypothèses du modèle (abstraction)

- **Le temps, la vitesse et la distance** n'y figurent pas. Ils deviennent des entrées calculées dans `fsm.c` : FIN (dernier segment parcouru), THERMIQUE (≥ 50,0 °C), DEFAUT (encodeur muet > 1 s, sens opposé > 500 ms, module I²C muet, SW5).
- **ACQUIT** représente un acquittement **accepté**. `fsm.c` ne produit cette entrée que si Fn (ou Touch En) est appuyé alors que la cause a disparu (signal PIR retombé, feu éteint, température revenue à 45,0 °C, E-Stop relâché, défaut disparu). Un appui sur Fn refusé ne produit aucune entrée.
- **Le sens de marche et la cause d'arrêt** sont des variables bornées tenues par `fsm.c`, et non des états. Le sens n'est choisi qu'à la sortie de PRET (alternance avant/arrière) : l'invariant « changement de sens seulement par PRET » découle de I2, I4 et I5. La cause affichée en ARRET_EVENEMENT est la plus prioritaire des causes actives.
- **Le mode** (choisi par Next/Back en PRET seulement) est porté par l'entrée de démarrage : DEMARRER_MANUEL ou DEMARRER_AUTONOME.
- **Entrées simultanées :** `fsm.c` construit un masque des conditions vraies et appelle `automate_choisir`, qui retient l'entrée la plus prioritaire (ordre de la liste `entrees`).
- **Choix de comportement :** en PRET, OBSTACLE, FEU et THERMIQUE ne changent pas l'état. Le véhicule est déjà à l'arrêt ; les DEL R1, R2 et Y1 reflètent la condition. En ARRET_URGENCE, DEFAUT est ignoré, car E-Stop est plus prioritaire.

## Invariants (11 : 5 imposés, 6 de l'équipe) — tous vérifiés

| N° | Type | Propriété |
|---|---|---|
| I1 | sortie | moteur = 0 dans INIT, PRET, ARRET_EVENEMENT, ARRET_URGENCE, DEFAUT (imposé) |
| I2 | interdit | aucune transition d'un état d'arrêt ou de défaut vers MANUEL ou AUTONOME (imposé) |
| I3 | toujours | ESTOP mène à ARRET_URGENCE depuis tous les états (imposé) |
| I4, I5 | interdit | pas de passage direct MANUEL ↔ AUTONOME : changement de sens ou de mode par PRET (imposé) |
| I6 | toujours | DEFAUT mène à DEFAUT depuis tous les états sauf ARRET_URGENCE (équipe) |
| I7 | toujours | ACQUIT ramène à PRET depuis ARRET_EVENEMENT, ARRET_URGENCE et DEFAUT (équipe) |
| I8 | sortie | son_continu = 1 implique moteur = 0 (équipe) |
| I9 | sortie | regulation = 1 implique moteur = 1 (équipe) |
| I10 | retour | PRET reste atteignable depuis tout état : aucun état piège (équipe) |
| I11 | accessible | les 7 états sont accessibles depuis INIT (équipe) |

La priorité des entrées simultanées (5e invariant imposé) est garantie par l'ordre de la liste `entrees` et par `automate_choisir`. Elle n'est pas un invariant de la table.

Résultat : **déterminisme OK, complétude OK (77 couples), 11 invariants OK, 7 états accessibles.**

## Contre-exemple (version fautive conservée)

**Erreur introduite :** en ARRET_EVENEMENT, un appui sur User en mode MANUEL relance directement le moteur (`ARRET_EVENEMENT --DEMARRER_MANUEL--> MANUEL`), sans acquittement.

**Rapport du vérificateur :**
```
invariant 2 (interdit) : ECHEC  I2 (impose) aucune reprise sans passer par PRET apres acquittement
contre-exemple : INIT --INIT_OK--> PRET --DEMARRER_MANUEL--> MANUEL --THERMIQUE--> ARRET_EVENEMENT --DEMARRER_MANUEL--> MANUEL
suite d'entrees : INIT_OK DEMARRER_MANUEL THERMIQUE DEMARRER_MANUEL
RESULTAT : ECHEC — 1 erreur(s)
```

**Explication :** après un arrêt sur la protection thermique, l'opérateur pourrait relancer le moteur sans que la cause ait disparu ni que l'arrêt ait été acquitté. C'est contraire à E9 (« aucune reprise automatique ») et à E19.

**Correction :** DEMARRER_MANUEL est sans effet (`"="`) en ARRET_EVENEMENT. La seule sortie est ACQUIT vers PRET. La nouvelle vérification donne OK.

## Commandes utilisées (depuis `hote/`)

```
python ../outils/automate.py verifier automate/automate.json --rapport automate/rapport_verificateur.txt
python ../outils/automate.py verifier automate/automate_fautif.json --rapport automate/rapport_verificateur_fautif.txt
python ../outils/automate.py generer automate/automate.json --inc ../Core/Inc --src ../Core/Src
make automate AUTOMATE=automate/automate.json SEQUENCE=automate/sequence1.txt   (puis 2 et 3)
```

`make automate` régénère dans `automate/gen/`, compile `test_automate` sur l'hôte, puis compare la trace du modèle à celle du code généré. Résultat : « RESULTAT : OK » pour les trois suites (10, 11 et 13 lignes identiques).

## Portée

La vérification porte sur le modèle fini. Elle ne prouve ni le matériel, ni les délais réels, ni la traduction des événements en entrées (`fsm.c`). Ces points relèvent des essais T11 à T18. Le branchement de `fsm.c` sur `automate_transition` et la commande `g` (autotest sur la cible) sont prévus entre les séances 2 et 3.
