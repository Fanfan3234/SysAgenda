#ifndef EVENT_H
#define EVENT_H

#include <stddef.h>

#define DATE_MAX 11
#define TIME_MAX 6
#define TITLE_MAX 128
#define DESC_MAX 256
#define EVENT_LINE_MAX (DATE_MAX + TIME_MAX + TITLE_MAX + DESC_MAX + 32)

typedef struct {
    int id;
    char date[DATE_MAX];
    char heure[TIME_MAX];
    char titre[TITLE_MAX];
    char description[DESC_MAX];
} Event;

void event_clean_field(char *text);
int event_to_csv( const Event *ev, char *buffer, size_t buffer_size);
int event_from_csv(const char *line, Event *ev);

#endif

