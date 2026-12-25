# SysAgenda

Francois Goddefroy

J'ai réalisé ce projet, l'objectif était de créer une application d'agenda / calendrier en C développée dans une optique de **programmation système POSIX** : séparation stricte entre l'interface utilisateur (processus parent) et la persistance CSV (processus fils) via un protocole IPC sur doubles tubes anonymes.

## Architecture

Le programme repose sur deux processus créés avec `fork()` et reliés par deux `pipe()` unidirectionnels :

```mermaid
flowchart LR
    Parent["Processus Parent (UI ncurses + souris)"]
    Child["Processus Fils (Backend & Storage POSIX)"]
    CSV[("data/agenda.csv")]

    Parent -- "p2c : PING, ADD, LIST, MOD, DEL, QUIT" --> Child
    Child -- "c2p : PONG, OK, DATA, END, NOTFOUND, ERR" --> Parent
    Child -- "open / read / write / rename" --> CSV
```

- **Parent (`main.c`, `ui.c`, `ipc.c`)** : gère l'affichage terminal (`ncurses`), les clics souris et les saisies utilisateur. Il n'accède jamais directement au fichier CSV.
- **Fils (`ipc.c`, `storage.c`, `event.c`)** : exécute les opérations CRUD via des appels système POSIX (`open`, `read`, `write`, `close`, `unlink`, `rename`) et garantit la cohérence lors des modifications/suppressions grâce à un fichier temporaire `.tmp`.
- **Arrêt propre** : commande `QUIT`, fermeture des extrémités de tubes inutilisées et attente via `waitpid()` pour éviter les processus zombies.

## Structure du projet

```text
SysAgenda/
├── include/
│   ├── event.h      # Modèle Event et sérialisation CSV
│   ├── storage.h    # Persistance fichier (appels système POSIX)
│   ├── ipc.h        # Canal IPC parent/fils (fork + pipes)
│   └── ui.h         # Interface ncurses
├── src/
│   ├── main.c       # Point d'entrée et orchestration IPC / UI
│   ├── event.c
│   ├── storage.c
│   ├── ipc.c
│   └── ui.c
├── Makefile
├── .gitignore
└── README.md
```

## Format de stockage

Les événements sont enregistrés dans `data/agenda.csv` (créé automatiquement au lancement) au format :

```csv
id;date;heure;titre;description
```

## Prérequis et compilation

Sous Ubuntu / Debian (ou WSL) :

```bash
sudo apt update && sudo apt install -y gcc make libncurses-dev
make
```

Pour nettoyer les fichiers compilés :

```bash
make clean
```

## Utilisation

Lancer avec le fichier par défaut (`data/agenda.csv`) :

```bash
./sysagenda
```

Ou avec un fichier d'agenda personnalisé :

```bash
./sysagenda mon_agenda.csv
```

*(Sous Windows / WSL, privilégier **Windows Terminal** ou le **terminal intégré de VS Code** pour une gestion fiable des clics souris.)*

### Contrôles

| Action | Souris | Clavier |
| :--- | :--- | :--- |
| Sélectionner un jour | Clic sur la case | Flèches directionnelles |
| Changer de mois | Clic sur `[<]` / `[>]` | `p` / `n` ou `PageUp` / `PageDown` |
| Sélectionner un événement | Clic dans la liste à droite | `Tab` |
| Ajouter un événement | Clic sur `[+ Ajouter]` | `a` |
| Modifier l'événement | Clic sur `[Modifier]` | `e` |
| Supprimer l'événement | Clic sur `[Supprimer]` | `s` ou `Suppr` |
| Quitter | Clic sur `[Quitter]` | `q` |

## Pistes d'évolution

- Validation stricte du format d'heure `HH:MM` également côté processus fils (`event.c`).
- Tri chronologique des événements d'un même jour.
- Factorisation des helpers I/O (`write_all`, `read_line_fd`) dans un module `io_utils` dédié.