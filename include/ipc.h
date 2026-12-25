#ifndef IPC_H
#define IPC_H

#include "event.h"
#include <sys/types.h>

#define IPC_MSG_MAX (EVENT_LINE_MAX + 32)

typedef struct {
    pid_t child_pid;
    int to_child_fd;
    int from_child_fd;
} IpcChannel;

int ipc_start(IpcChannel *chan, const char *agenda_path);
int ipc_stop(IpcChannel *chan);
int ipc_ping(const IpcChannel *chan);
int ipc_add(const IpcChannel *chan, Event *ev);
int ipc_list(const IpcChannel *chan, Event *events, size_t max_events);
int ipc_update(const IpcChannel *chan, const Event *updated);
int ipc_delete(const IpcChannel *chan, int id);

#endif