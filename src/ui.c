#include "ui.h"

#include <ncurses.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define UI_MAX_EVENTS 256

#define BTN_PREV_Y 2
#define BTN_PREV_X 2
#define BTN_NEXT_Y 2
#define BTN_NEXT_X 33

#define CAL_Y 4
#define CAL_X 2
#define CELL_W 5
#define CELL_H 2

#define PANEL_Y 2
#define PANEL_X 40
#define PANEL_LIST_Y 4
#define PANEL_MAX_ROWS 12

#define BTN_BAR_Y 17
#define BTN_ADD_X 2
#define BTN_ADD_W 11
#define BTN_MOD_X 15
#define BTN_MOD_W 10
#define BTN_DEL_X 27
#define BTN_DEL_W 11
#define BTN_QUIT_X 40
#define BTN_QUIT_W 9

static const char *const MONTH_NAMES[13] = {
    "", "Janvier", "Fevrier", "Mars", "Avril", "Mai", "Juin",
    "Juillet", "Aout", "Septembre", "Octobre", "Novembre", "Decembre"
};

typedef struct {
    IpcChannel *chan;
    int year;
    int month;
    int selected_day;
    int selected_ev;
    Event all_events[UI_MAX_EVENTS];
    int all_count;
    Event day_events[UI_MAX_EVENTS];
    int day_count;
    char status[128];
    int status_is_error;
    int running;
} UiState;

static int is_leap_year(int year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static int days_in_month(int year, int month) {
    static const int days[13] = {
        0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    if (month < 1 || month > 12) {
        return 30;
    }
    if (month == 2 && is_leap_year(year)) {
        return 29;
    }
    return days[month];
}

static int first_weekday_mon(int year, int month) {
    struct tm t;
    memset(&t, 0, sizeof(t));
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = 1;
    t.tm_isdst = -1;
    if (mktime(&t) == (time_t)-1) {
        return 0;
    }
    /* tm_wday : 0 = dimanche, 1 = lundi ... 6 = samedi */
    return (t.tm_wday + 6) % 7;
}

static void clamp_day(UiState *st) {
    int max_day = days_in_month(st->year, st->month);
    if (st->selected_day < 1) {
        st->selected_day = 1;
    } else if (st->selected_day > max_day) {
        st->selected_day = max_day;
    }
}

static void set_status(UiState *st, const char *msg, int is_error) {
    snprintf(st->status, sizeof(st->status), "%s", msg);
    st->status_is_error = is_error;
}

static void format_date(char *buf, size_t size, int year, int month, int day) {
    snprintf(buf, size, "%04d-%02d-%02d", year, month, day);
}

static int count_events_for_day(const UiState *st, int year, int month, int day) {
    char target[40];
    format_date(target, sizeof(target), year, month, day);
    int count = 0;
    for (int i = 0; i < st->all_count; i++) {
        if (strcmp(st->all_events[i].date, target) == 0) {
            count++;
        }
    }
    return count;
}

static void refresh_day_events(UiState *st) {
    char target[40];
    format_date(target, sizeof(target), st->year, st->month, st->selected_day);
    st->day_count = 0;
    for (int i = 0; i < st->all_count; i++) {
        if (strcmp(st->all_events[i].date, target) == 0) {
            st->day_events[st->day_count++] = st->all_events[i];
        }
    }
    if (st->day_count == 0) {
        st->selected_ev = 0;
    } else if (st->selected_ev >= st->day_count) {
        st->selected_ev = st->day_count - 1;
    } else if (st->selected_ev < 0) {
        st->selected_ev = 0;
    }
}

static int reload_events(UiState *st) {
    int count = ipc_list(st->chan, st->all_events, UI_MAX_EVENTS);
    if (count < 0) {
        set_status(st, "Erreur IPC lors du chargement des evenements.", 1);
        return -1;
    }
    st->all_count = count;
    refresh_day_events(st);
    return 0;
}

static void change_month(UiState *st, int delta) {
    st->month += delta;
    while (st->month < 1) {
        st->month += 12;
        st->year--;
    }
    while (st->month > 12) {
        st->month -= 12;
        st->year++;
    }
    clamp_day(st);
    refresh_day_events(st);
}

static int day_list_scroll_start(const UiState *st) {
    if (st->selected_ev >= PANEL_MAX_ROWS) {
        return st->selected_ev - PANEL_MAX_ROWS + 1;
    }
    return 0;
}

static void draw_calendar(const UiState *st) {
    attron(COLOR_PAIR(1) | A_BOLD);
    mvaddstr(BTN_PREV_Y, BTN_PREV_X, "[<]");
    mvaddstr(BTN_NEXT_Y, BTN_NEXT_X, "[>]");
    attroff(COLOR_PAIR(1) | A_BOLD);

    char header[64];
    snprintf(header, sizeof(header), "%s %d", MONTH_NAMES[st->month], st->year);
    int hx = 7 + (25 - (int)strlen(header)) / 2;
    if (hx < 7) {
        hx = 7;
    }
    attron(A_BOLD);
    mvaddstr(BTN_PREV_Y, hx, header);
    attroff(A_BOLD);

    mvaddstr(CAL_Y - 1, CAL_X, " Lun  Mar  Mer  Jeu  Ven  Sam  Dim");

    int offset = first_weekday_mon(st->year, st->month);
    int max_day = days_in_month(st->year, st->month);

    for (int day = 1; day <= max_day; day++) {
        int idx = offset + day - 1;
        int row = idx / 7;
        int col = idx % 7;
        int cy = CAL_Y + row * CELL_H;
        int cx = CAL_X + col * CELL_W;
        int ev_count = count_events_for_day(st, st->year, st->month, day);

        if (day == st->selected_day) {
            attron(COLOR_PAIR(2) | A_BOLD);
            mvprintw(cy, cx, "[%2d]", day);
            attroff(COLOR_PAIR(2) | A_BOLD);
        } else if (ev_count > 0) {
            attron(COLOR_PAIR(3) | A_BOLD);
            mvprintw(cy, cx, " %2d ", day);
            attroff(COLOR_PAIR(3) | A_BOLD);
        } else {
            mvprintw(cy, cx, " %2d ", day);
        }

        if (ev_count > 0) {
            attron(COLOR_PAIR(3));
            if (ev_count > 9) {
                mvaddstr(cy + 1, cx, "(9+)");
            } else {
                mvprintw(cy + 1, cx, " (%d)", ev_count);
            }
            attroff(COLOR_PAIR(3));
        }
    }
}

static void draw_day_panel(const UiState *st) {
    mvvline(PANEL_Y, PANEL_X - 2, 0, 14);

    attron(COLOR_PAIR(1) | A_BOLD);
    mvprintw(PANEL_Y, PANEL_X, "Evenements du %02d/%02d/%04d (%d)",
             st->selected_day, st->month, st->year, st->day_count);
    attroff(COLOR_PAIR(1) | A_BOLD);

    mvhline(PANEL_Y + 1, PANEL_X, 0, COLS - PANEL_X - 1);

    if (st->day_count == 0) {
        mvaddstr(PANEL_LIST_Y, PANEL_X, "(aucun evenement)");
        return;
    }

    int start = day_list_scroll_start(st);
    int avail = COLS - PANEL_X - 8;
    if (avail < 1) {
        avail = 1;
    }

    for (int i = 0; i < PANEL_MAX_ROWS && start + i < st->day_count; i++) {
        int ev_idx = start + i;
        const Event *ev = &st->day_events[ev_idx];
        int y = PANEL_LIST_Y + i;

        if (ev_idx == st->selected_ev) {
            attron(COLOR_PAIR(2) | A_BOLD);
            mvprintw(y, PANEL_X, " %.5s %.*s", ev->heure, avail, ev->titre);
            attroff(COLOR_PAIR(2) | A_BOLD);
        } else {
            mvprintw(y, PANEL_X, " %.5s %.*s", ev->heure, avail, ev->titre);
        }
    }
}

static void draw_buttons_and_status(const UiState *st) {
    mvhline(BTN_BAR_Y - 1, 0, 0, COLS);

    attron(COLOR_PAIR(4) | A_BOLD);
    mvaddstr(BTN_BAR_Y, BTN_ADD_X, "[+ Ajouter]");
    attroff(COLOR_PAIR(4) | A_BOLD);

    attron(COLOR_PAIR(1));
    mvaddstr(BTN_BAR_Y, BTN_MOD_X, "[Modifier]");
    mvaddstr(BTN_BAR_Y, BTN_DEL_X, "[Supprimer]");
    mvaddstr(BTN_BAR_Y, BTN_QUIT_X, "[Quitter]");
    attroff(COLOR_PAIR(1));

    if (st->day_count > 0 && st->selected_ev >= 0 && st->selected_ev < st->day_count) {
        const char *desc = st->day_events[st->selected_ev].description;
        int avail = COLS - 12;
        if (avail < 1) {
            avail = 1;
        }
        mvprintw(18, 2, "Detail : %.*s", avail,
                 (desc[0] != '\0') ? desc : "(aucune description)");
    }

    mvhline(19, 0, 0, COLS);
    mvaddstr(20, 2, "Clic/Fleches: naviguer | a: ajout | e: modif | s: suppr | q: quitter");

    if (st->status[0] != '\0') {
        int pair = st->status_is_error ? 5 : 4;
        attron(COLOR_PAIR(pair));
        mvprintw(21, 2, "%.*s", COLS - 4, st->status);
        attroff(COLOR_PAIR(pair));
    }
}

static void draw_ui(const UiState *st) {
    erase();

    if (LINES < 22 || COLS < 78) {
        mvaddstr(0, 0, "Agrandissez le terminal (minimum 78x22) puis appuyez sur une touche.");
        refresh();
        return;
    }

    attron(COLOR_PAIR(1) | A_BOLD);
    mvaddstr(0, 2, "SysAgenda - Agenda Systeme (IPC fork/pipe + CSV)");
    attroff(COLOR_PAIR(1) | A_BOLD);

    draw_calendar(st);
    draw_day_panel(st);
    draw_buttons_and_status(st);

    refresh();
}

static void prompt_line(int y, int x, const char *label, char *out, size_t out_size, int keep_if_empty) {
    move(y, x);
    clrtoeol();
    mvprintw(y, x, "%s", label);
    refresh();

    char buf[DESC_MAX];
    size_t max_read = (out_size < sizeof(buf)) ? out_size : sizeof(buf);
    if (max_read < 2) {
        return;
    }

    echo();
    curs_set(1);
    getnstr(buf, (int)(max_read - 1));
    noecho();
    curs_set(0);

    if (buf[0] != '\0' || !keep_if_empty) {
        snprintf(out, out_size, "%s", buf);
    }
}

static int is_valid_time(const char *s) {
    if (s == NULL || strlen(s) != 5 || s[2] != ':') {
        return 0;
    }

    if (s[0] < '0' || s[0] > '9' ||
        s[1] < '0' || s[1] > '9' ||
        s[3] < '0' || s[3] > '9' ||
        s[4] < '0' || s[4] > '9') {
        return 0;
    }

    int hour = (s[0] - '0') * 10 + (s[1] - '0');
    int min = (s[3] - '0') * 10 + (s[4] - '0');

    return (hour <= 23 && min <= 59);
}

static int edit_event_form(UiState *st, Event *ev, int is_edit) {
    char date_tmp[40];
    if (!is_edit) {
        memset(ev, 0, sizeof(*ev));
        format_date(date_tmp, sizeof(date_tmp), st->year, st->month, st->selected_day);
        snprintf(ev->date, sizeof(ev->date), "%.10s", date_tmp);
        snprintf(ev->heure, sizeof(ev->heure), "09:00");
    }

    move(18, 0);
    clrtoeol();
    move(19, 0);
    clrtoeol();
    move(20, 0);
    clrtoeol();
    move(21, 0);
    clrtoeol();

    attron(COLOR_PAIR(1) | A_BOLD);
    mvprintw(18, 2, "%s (%s) - Entree vide pour %s",
             is_edit ? "Modifier l'evenement" : "Nouvel evenement",
             ev->date,
             is_edit ? "conserver" : "valeur par defaut/annuler");
    attroff(COLOR_PAIR(1) | A_BOLD);

    char lbl_heure[64];
    char lbl_titre[64];
    char lbl_desc[64];
    snprintf(lbl_heure, sizeof(lbl_heure), "Heure [%.5s] : ", ev->heure);
    snprintf(lbl_titre, sizeof(lbl_titre), "Titre [%.20s] : ", is_edit ? ev->titre : "obligatoire");
    snprintf(lbl_desc, sizeof(lbl_desc), "Desc [%.20s] : ", is_edit ? ev->description : "optionnel");

    char tmp_heure[sizeof(ev->heure)];
    snprintf(tmp_heure, sizeof(tmp_heure), "%s", ev->heure);

    while (1) {
        prompt_line(19, 2, lbl_heure, tmp_heure, sizeof(tmp_heure), 1);
        if (is_valid_time(tmp_heure)) {
            snprintf(ev->heure, sizeof(ev->heure), "%s", tmp_heure);
            move(21, 0);
            clrtoeol();
            break;
        }
        snprintf(tmp_heure, sizeof(tmp_heure), "%s", ev->heure);
        move(21, 0);
        clrtoeol();
        attron(COLOR_PAIR(5));
        mvaddstr(21, 2, "Heure invalide : format attendu HH:MM (ex: 09:30, 00:00 a 23:59).");
        attroff(COLOR_PAIR(5));
        refresh();
    }
    prompt_line(20, 2, lbl_titre, ev->titre, sizeof(ev->titre), is_edit);
    prompt_line(21, 2, lbl_desc, ev->description, sizeof(ev->description), is_edit);

    if (ev->heure[0] == '\0') {
        snprintf(ev->heure, sizeof(ev->heure), "00:00");
    }
    if (ev->titre[0] == '\0') {
        set_status(st, "Action annulee (titre vide).", 1);
        return 0;
    }

    return 1;
}

static void action_add(UiState *st) {
    Event ev;
    if (!edit_event_form(st, &ev, 0)) {
        return;
    }
    if (ipc_add(st->chan, &ev) == 0) {
        reload_events(st);
        set_status(st, "Evenement ajoute.", 0);
    } else {
        set_status(st, "Erreur IPC lors de l'ajout.", 1);
    }
}

static void action_edit(UiState *st) {
    if (st->day_count == 0) {
        set_status(st, "Aucun evenement a modifier ce jour.", 1);
        return;
    }
    Event ev = st->day_events[st->selected_ev];
    if (!edit_event_form(st, &ev, 1)) {
        return;
    }
    int r = ipc_update(st->chan, &ev);
    if (r == 0) {
        reload_events(st);
        set_status(st, "Evenement modifie.", 0);
    } else if (r == 1) {
        set_status(st, "Evenement introuvable.", 1);
    } else {
        set_status(st, "Erreur IPC lors de la modification.", 1);
    }
}

static void action_delete(UiState *st) {
    if (st->day_count == 0) {
        set_status(st, "Aucun evenement a supprimer ce jour.", 1);
        return;
    }
    const Event *ev = &st->day_events[st->selected_ev];
    move(21, 0);
    clrtoeol();
    attron(COLOR_PAIR(5) | A_BOLD);
    mvprintw(21, 2, "Supprimer \"%.30s\" ? (o/n) : ", ev->titre);
    attroff(COLOR_PAIR(5) | A_BOLD);
    refresh();

    int ch = getch();
    if (ch != 'o' && ch != 'O' && ch != 'y' && ch != 'Y') {
        set_status(st, "Suppression annulee.", 0);
        return;
    }

    int r = ipc_delete(st->chan, ev->id);
    if (r == 0) {
        reload_events(st);
        set_status(st, "Evenement supprime.", 0);
    } else if (r == 1) {
        set_status(st, "Evenement introuvable.", 1);
    } else {
        set_status(st, "Erreur IPC lors de la suppression.", 1);
    }
}

static void move_day(UiState *st, int delta) {
    int target = st->selected_day + delta;
    if (target < 1) {
        change_month(st, -1);
        st->selected_day = days_in_month(st->year, st->month);
        refresh_day_events(st);
    } else if (target > days_in_month(st->year, st->month)) {
        change_month(st, 1);
        st->selected_day = 1;
        refresh_day_events(st);
    } else {
        st->selected_day = target;
        refresh_day_events(st);
    }
}

static void handle_mouse(UiState *st, const MEVENT *mev) {
    if (!(mev->bstate & BUTTON1_CLICKED)) {
        return;
    }

    int my = mev->y;
    int mx = mev->x;

    if (my == BTN_PREV_Y && mx >= BTN_PREV_X && mx < BTN_PREV_X + 3) {
        change_month(st, -1);
        return;
    }
    if (my == BTN_NEXT_Y && mx >= BTN_NEXT_X && mx < BTN_NEXT_X + 3) {
        change_month(st, 1);
        return;
    }

    if (my >= CAL_Y && my < CAL_Y + 6 * CELL_H &&
        mx >= CAL_X && mx < CAL_X + 7 * CELL_W) {
        int row = (my - CAL_Y) / CELL_H;
        int col = (mx - CAL_X) / CELL_W;
        int offset = first_weekday_mon(st->year, st->month);
        int day = row * 7 + col - offset + 1;
        if (day >= 1 && day <= days_in_month(st->year, st->month)) {
            st->selected_day = day;
            refresh_day_events(st);
        }
        return;
    }

    if (my >= PANEL_LIST_Y && my < PANEL_LIST_Y + PANEL_MAX_ROWS &&
        mx >= PANEL_X && mx < COLS) {
        int idx = day_list_scroll_start(st) + (my - PANEL_LIST_Y);
        if (idx >= 0 && idx < st->day_count) {
            st->selected_ev = idx;
        }
        return;
    }

    if (my == BTN_BAR_Y) {
        if (mx >= BTN_ADD_X && mx < BTN_ADD_X + BTN_ADD_W) {
            action_add(st);
        } else if (mx >= BTN_MOD_X && mx < BTN_MOD_X + BTN_MOD_W) {
            action_edit(st);
        } else if (mx >= BTN_DEL_X && mx < BTN_DEL_X + BTN_DEL_W) {
            action_delete(st);
        } else if (mx >= BTN_QUIT_X && mx < BTN_QUIT_X + BTN_QUIT_W) {
            st->running = 0;
        }
    }
}

int ui_run(IpcChannel *chan) {
    if (chan == NULL) {
        return -1;
    }

    UiState st;
    memset(&st, 0, sizeof(st));
    st.chan = chan;
    st.running = 1;

    time_t now = time(NULL);
    struct tm *tm_now = localtime(&now);
    if (tm_now != NULL) {
        st.year = tm_now->tm_year + 1900;
        st.month = tm_now->tm_mon + 1;
        st.selected_day = tm_now->tm_mday;
    } else {
        st.year = 2026;
        st.month = 1;
        st.selected_day = 1;
    }

    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(0);
    mousemask(BUTTON1_CLICKED, NULL);
    mouseinterval(200);

    if (has_colors()) {
        start_color();
        use_default_colors();
        init_pair(1, COLOR_CYAN, -1);
        init_pair(2, COLOR_BLACK, COLOR_CYAN);
        init_pair(3, COLOR_YELLOW, -1);
        init_pair(4, COLOR_GREEN, -1);
        init_pair(5, COLOR_RED, -1);
    }

    reload_events(&st);
    set_status(&st, "Pret. Cliquez sur une case ou utilisez les fleches.", 0);

    while (st.running) {
        draw_ui(&st);
        int ch = getch();

        if (ch == KEY_MOUSE) {
            MEVENT mev;
            if (getmouse(&mev) == OK) {
                handle_mouse(&st, &mev);
            }
        } else if (ch == KEY_LEFT) {
            move_day(&st, -1);
        } else if (ch == KEY_RIGHT) {
            move_day(&st, 1);
        } else if (ch == KEY_UP) {
            move_day(&st, -7);
        } else if (ch == KEY_DOWN) {
            move_day(&st, 7);
        } else if (ch == KEY_PPAGE || ch == 'p') {
            change_month(&st, -1);
        } else if (ch == KEY_NPAGE || ch == 'n') {
            change_month(&st, 1);
        } else if (ch == '\t' && st.day_count > 0) {
            st.selected_ev = (st.selected_ev + 1) % st.day_count;
        } else if (ch == 'a' || ch == 'A') {
            action_add(&st);
        } else if (ch == 'e' || ch == 'E') {
            action_edit(&st);
        } else if (ch == 's' || ch == 'S' || ch == KEY_DC) {
            action_delete(&st);
        } else if (ch == 'q' || ch == 'Q') {
            st.running = 0;
        }
    }

    endwin();
    return 0;
}