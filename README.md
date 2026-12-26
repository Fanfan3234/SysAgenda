# SysAgenda

Francois Goddefroy

J'ai réalisé ce projet, l'objectif était de créer une application d'agenda / calendrier en C développée dans une optique de **programmation système POSIX** : séparation stricte entre l'interface utilisateur (processus parent) et la persistance CSV (processus fils) via un protocole IPC maison sur doubles tubes anonymes.

Le projet propose **deux interfaces interchangeables** qui partagent exactement le même backend et le même fichier `data/agenda.csv` :
- **Interface terminal (TUI)** avec `ncurses` et support souris.
- **Interface web locale** servie en C pur via des sockets TCP POSIX sur `127.0.0.1:8080`.

## Architecture

Chaque exécutable crée un processus fils avec `fork()` relié par deux `pipe()` unidirectionnels (`PING`, `ADD`, `LIST`, `MOD`, `DEL`, `QUIT` ↔ `PONG`, `OK`, `DATA`, `END`, `NOTFOUND`, `ERR`) :

```mermaid
flowchart LR
    TUI["Parent TUI (main.c + ui.c / ncurses)"]
    Web["Parent Web (web_main.c / sockets POSIX)"]
    Browser["Navigateur (web/index.html)"]
    Child["Processus Fils (ipc.c + storage.c + event.c)"]
    CSV[("data/agenda.csv")]

    Browser -- "HTTP / JSON + Form (127.0.0.1:8080)" --> Web
    TUI -- "p2c / c2p (fork + pipes)" --> Child
    Web -- "p2c / c2p (fork + pipes)" --> Child
    Child -- "open / read / write / rename" --> CSV
```

- **Backend & Stockage (`ipc.c`, `storage.c`, `event.c`)** : opérations CRUD via appels système POSIX (`open`, `read`, `write`, `close`, `unlink`, `rename`) et écriture atomique par fichier temporaire `.tmp`.
- **Frontend TUI (`main.c`, `ui.c`)** : grille calendrier cliquable, raccourcis clavier et validation `HH:MM` dans le terminal.
- **Frontend Web (`web_main.c`, `web/index.html`)** : mini serveur HTTP local écoutant uniquement sur `INADDR_LOOPBACK` (`127.0.0.1`), API REST minimale, décodage `application/x-www-form-urlencoded`, validation date/heure/titre et rendu JSON échappé.
- **Arrêt propre** : gestion de `SIGINT`/`SIGTERM`, fermeture des descripteurs inutilisés et `waitpid()` pour éviter les processus zombies.

## Structure du projet

```text
SysAgenda/
├── include/
│   ├── event.h      # Modèle Event et sérialisation CSV
│   ├── storage.h    # Persistance fichier (appels système POSIX)
│   ├── ipc.h        # Canal IPC parent/fils (fork + pipes)
│   └── ui.h         # Interface ncurses
├── src/
│   ├── main.c       # Point d'entrée TUI (ncurses)
│   ├── web_main.c   # Point d'entrée Web (serveur HTTP POSIX)
│   ├── event.c
│   ├── storage.c
│   ├── ipc.c
│   └── ui.c
├── web/
│   └── index.html   # Interface calendrier web (HTML/CSS/JS natifs)
├── Makefile
├── .gitignore
└── README.md
```

## Format de stockage

Les événements sont enregistrés dans `data/agenda.csv` (créé automatiquement au lancement) :

```csv
id;date;heure;titre;description
```

## Prérequis et compilation

Sous Ubuntu / Debian (ou WSL 1) :

```bash
sudo apt update && sudo apt install -y gcc make libncurses-dev
make       # Compile la version terminal : ./sysagenda
make web   # Compile la version web :      ./sysagenda-web
```

Pour nettoyer tous les fichiers compilés :

```bash
make clean
```

## Utilisation

### 1. Interface terminal (`ncurses`)

```bash
./sysagenda                   # Utilise data/agenda.csv
./sysagenda mon_agenda.csv    # Fichier personnalisé
```

| Action | Souris | Clavier |
| :--- | :--- | :--- |
| Sélectionner un jour | Clic sur la case | Flèches directionnelles |
| Changer de mois | Clic sur `[<]` / `[>]` | `p` / `n` ou `PageUp` / `PageDown` |
| Sélectionner un événement | Clic dans la liste à droite | `Tab` |
| Ajouter / Modifier / Supprimer | Boutons en bas | `a` / `e` / `s` (ou `Suppr`) |
| Quitter | Clic sur `[Quitter]` | `q` |

### 2. Interface web locale

```bash
./sysagenda-web                   # Utilise data/agenda.csv
./sysagenda-web mon_agenda.csv    # Fichier personnalisé
```

Ouvrir ensuite `http://127.0.0.1:8080` dans un navigateur (`Ctrl+C` dans le terminal pour arrêter proprement).

#### Routes HTTP exposées

| Méthode | Route | Description |
| :--- | :--- | :--- |
| `GET` | `/` | Sert l'interface `web/index.html` |
| `GET` | `/api/events` | Liste tous les événements au format JSON |
| `POST` | `/api/events` | Ajoute un événement (`application/x-www-form-urlencoded`) |
| `PUT` | `/api/events/<id>` | Modifie un événement existant |
| `DELETE` | `/api/events/<id>` | Supprime un événement par son identifiant |

## Pistes d'évolution

- Factoriser la validation (`date` / `heure`) dans `event.c` pour l'appliquer aussi côté processus fils.
- Trier les événements d'un même jour par ordre chronologique dans la version `ncurses`.
- Factoriser les utilitaires d'E/S (`write_all`, `read_line_fd`) dans un module `io_utils`.
- Ajouter un client natif C++ Windows consommant la même API HTTP locale.