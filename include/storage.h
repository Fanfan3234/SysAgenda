#ifndef STORAGE_H
#define STORAGE_H

#include "event.h"

#define DEFAULT_AGENDA_PATH "data/agenda.csv"

int storage_next_id(const char *path);
int storage_add(const char *path, Event *ev);
int storage_list(const char *path, Event *events, size_t max_events);
int storage_update(const char *path, const Event *updated);
int storage_delete(const char *path, int id);

#endif