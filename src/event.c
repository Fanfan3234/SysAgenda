#include "event.h"
#include <stdio.h>
#include <string.h>

void event_clean_field(char *text) {
    if (text == NULL) {
        return;
    }

    for (size_t i = 0; text[i] != '\0'; i++) {
        if (text[i] == ';' || text[i] == '\n' || text[i] == '\r') {
            text[i] = ' ';
        }
    }
}

int event_to_csv(const Event *ev, char *buffer, size_t buffer_size) {
    if (ev == NULL || buffer == NULL || buffer_size == 0) {
        return -1;
    }

    int written = snprintf(
        buffer,
        buffer_size,
        "%d;%s;%s;%s;%s\n",
        ev->id,
        ev->date, 
        ev->heure, 
        ev->titre, 
        ev->description
    );

    if (written < 0 || (size_t)written >= buffer_size) {
        return -1;
    }

    return 0;
}

int event_from_csv(const char *line, Event *ev) {
    if (line == NULL || ev == NULL) {
        return -1;
    }

    memset(ev, 0, sizeof(*ev));

    int parsed = sscanf(
        line,
        "%d;%10[^;];%5[^;];%127[^;];%255[^\r\n]",
        &ev->id,
        ev->date,
        ev->heure,
        ev->titre,
        ev->description
    );

    if (parsed < 4) {
        return -1;
    }

    return 0;
}
