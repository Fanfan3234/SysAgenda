#include "ipc.h"
#include "ui.h"

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

#define DEFAULT_AGENDA_FILE "data/agenda.csv"

int main(int argc, char **argv) {
    const char *agenda_path = (argc > 1) ? argv[1] : DEFAULT_AGENDA_FILE;

    if (argc <= 1 && mkdir("data", 0755) < 0 && errno != EEXIST) {
        perror("mkdir data");
        return 1;
    }

    IpcChannel chan;
    if (ipc_start(&chan, agenda_path) < 0) {
        fprintf(stderr, "Erreur : impossible de demarrer le processus fils.\n");
        return 1;
    }

    if (ipc_ping(&chan) < 0) {
        fprintf(stderr, "Erreur : le processus fils ne repond pas (PING).\n");
        ipc_stop(&chan);
        return 1;
    }

    int ui_ret = ui_run(&chan);
    int stop_ret = ipc_stop(&chan);

    if (ui_ret < 0 || stop_ret < 0) {
        return 1;
    }

    return 0;
}