#include "ipc.h"
#include "storage.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define IPC_MAX_EVENTS 256

static int write_all(int fd, const char *buf, size_t len) {
    size_t total = 0;

    while (total < len) {
        ssize_t n = write(fd, buf + total, len - total);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        total += (size_t)n;
    }

    return 0;
}

static int read_line_fd(int fd, char *buf, size_t buf_size) {
    if (buf == NULL || buf_size < 2) {
        return -1;
    }

    size_t i = 0;
    char c;

    while (i < buf_size - 1) {
        ssize_t n = read(fd, &c, 1);
        if (n == 0) {
            if (i == 0) {
                return 0;
            }
            break;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }

        buf[i++] = c;
        if (c == '\n') {
            break;
        }
    }

    buf[i] = '\0';
    return 1;
}

static int send_line(int fd, const char *msg) {
    return write_all(fd, msg, strlen(msg));
}

static void child_loop(int read_fd, int write_fd, const char *agenda_path) {
    char req[IPC_MSG_MAX];
    char resp[IPC_MSG_MAX];
    char csv[EVENT_LINE_MAX];
    Event events[IPC_MAX_EVENTS];

    while (read_line_fd(read_fd, req, sizeof(req)) == 1) {
        if (strcmp(req, "PING\n") == 0) {
            if (send_line(write_fd, "PONG\n") < 0) {
                break;
            }
        } else if (strcmp(req, "QUIT\n") == 0) {
            send_line(write_fd, "OK\n");
            break;
        } else if (strncmp(req, "ADD;", 4) == 0) {
            Event ev;
            if (event_from_csv(req + 4, &ev) == 0 && storage_add(agenda_path, &ev) == 0) {
                snprintf(resp, sizeof(resp), "OK;%d\n", ev.id);
                if (send_line(write_fd, resp) < 0) {
                    break;
                }
            } else {
                if (send_line(write_fd, "ERR\n") < 0) {
                    break;
                }
            }
        } else if (strcmp(req, "LIST\n") == 0) {
            int count = storage_list(agenda_path, events, IPC_MAX_EVENTS);
            if (count < 0) {
                if (send_line(write_fd, "ERR\n") < 0) {
                    break;
                }
                continue;
            }
            int ok = 1;
            for (int i = 0; i < count; i++) {
                if (event_to_csv(&events[i], csv, sizeof(csv)) < 0) {
                    continue;
                }
                int len = snprintf(resp, sizeof(resp), "DATA;%s", csv);
                if (len < 0 || (size_t)len >= sizeof(resp) || send_line(write_fd, resp) < 0) {
                    ok = 0;
                    break;
                }
            }
            if (!ok || send_line(write_fd, "END\n") < 0) {
                break;
            }
        } else if (strncmp(req, "MOD;", 4) == 0) {
            Event ev;
            if (event_from_csv(req + 4, &ev) < 0) {
                if (send_line(write_fd, "ERR\n") < 0) {
                    break;
                }
                continue;
            }
            int r = storage_update(agenda_path, &ev);
            const char *msg = (r == 0) ? "OK\n" : (r == 1 ? "NOTFOUND\n" : "ERR\n");
            if (send_line(write_fd, msg) < 0) {
                break;
            }
        } else if (strncmp(req, "DEL;", 4) == 0) {
            int id = 0;
            if (sscanf(req + 4, "%d", &id) != 1) {
                if (send_line(write_fd, "ERR\n") < 0) {
                    break;
                }
                continue;
            }
            int r = storage_delete(agenda_path, id);
            const char *msg = (r == 0) ? "OK\n" : (r == 1 ? "NOTFOUND\n" : "ERR\n");
            if (send_line(write_fd, msg) < 0) {
                break;
            }
        } else {
            if (send_line(write_fd, "ERR\n") < 0) {
                break;
            }
        }
    }
}

int ipc_start(IpcChannel *chan, const char *agenda_path) {
    if (chan == NULL || agenda_path == NULL) {
        return -1;
    }

    chan->child_pid = -1;
    chan->to_child_fd = -1;
    chan->from_child_fd = -1;

    int p2c[2];
    int c2p[2];

    if (pipe(p2c) < 0) {
        return -1;
    }
    if (pipe(c2p) < 0) {
        close(p2c[0]);
        close(p2c[1]);
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(p2c[0]);
        close(p2c[1]);
        close(c2p[0]);
        close(c2p[1]);
        return -1;
    }

    if (pid == 0) {
        close(p2c[1]);
        close(c2p[0]);
        child_loop(p2c[0], c2p[1], agenda_path);
        close(p2c[0]);
        close(c2p[1]);
        _exit(0);
    }

    close(p2c[0]);
    close(c2p[1]);

    chan->child_pid = pid;
    chan->to_child_fd = p2c[1];
    chan->from_child_fd = c2p[0];

    return 0;
}

int ipc_stop(IpcChannel *chan) {
    if (chan == NULL) {
        return -1;
    }

    char resp[IPC_MSG_MAX];
    if (chan->to_child_fd >= 0) {
        if (send_line(chan->to_child_fd, "QUIT\n") == 0 && chan->from_child_fd >= 0) {
            read_line_fd(chan->from_child_fd, resp, sizeof(resp));
        }
        close(chan->to_child_fd);
        chan->to_child_fd = -1;
    }

    if (chan->from_child_fd >= 0) {
        close(chan->from_child_fd);
        chan->from_child_fd = -1;
    }

    int ret = 0;
    if (chan->child_pid > 0) {
        int status = 0;
        while (waitpid(chan->child_pid, &status, 0) < 0) {
            if (errno == EINTR) {
                continue;
            }
            ret = -1;
            break;
        }
        chan->child_pid = -1;
    }

    return ret;
}

int ipc_ping(const IpcChannel *chan) {
    if (chan == NULL || chan->to_child_fd < 0 || chan->from_child_fd < 0) {
        return -1;
    }

    if (send_line(chan->to_child_fd, "PING\n") < 0) {
        return -1;
    }

    char resp[IPC_MSG_MAX];
    if (read_line_fd(chan->from_child_fd, resp, sizeof(resp)) != 1) {
        return -1;
    }

    return (strcmp(resp, "PONG\n") == 0) ? 0 : -1;
}

int ipc_add(const IpcChannel *chan, Event *ev) {
    if (chan == NULL || ev == NULL || chan->to_child_fd < 0 || chan->from_child_fd < 0) {
        return -1;
    }

    Event copy = *ev;
    copy.id = 0;
    event_clean_field(copy.date);
    event_clean_field(copy.heure);
    event_clean_field(copy.titre);
    event_clean_field(copy.description);

    char csv[EVENT_LINE_MAX];
    if (event_to_csv(&copy, csv, sizeof(csv)) < 0) {
        return -1;
    }

    char req[IPC_MSG_MAX];
    int len = snprintf(req, sizeof(req), "ADD;%s", csv);
    if (len < 0 || (size_t)len >= sizeof(req)) {
        return -1;
    }

    if (send_line(chan->to_child_fd, req) < 0) {
        return -1;
    }

    char resp[IPC_MSG_MAX];
    if (read_line_fd(chan->from_child_fd, resp, sizeof(resp)) != 1) {
        return -1;
    }

    int new_id = 0;
    if (sscanf(resp, "OK;%d", &new_id) != 1) {
        return -1;
    }

    ev->id = new_id;
    return 0;
}

int ipc_list(const IpcChannel *chan, Event *events, size_t max_events) {
    if (chan == NULL || events == NULL || chan->to_child_fd < 0 || chan->from_child_fd < 0) {
        return -1;
    }
    if (max_events == 0) {
        return 0;
    }

    if (send_line(chan->to_child_fd, "LIST\n") < 0) {
        return -1;
    }

    char resp[IPC_MSG_MAX];
    size_t count = 0;

    while (read_line_fd(chan->from_child_fd, resp, sizeof(resp)) == 1) {
        if (strcmp(resp, "END\n") == 0) {
            return (int)count;
        }
        if (strcmp(resp, "ERR\n") == 0) {
            return -1;
        }
        if (strncmp(resp, "DATA;", 5) == 0) {
            if (count < max_events && event_from_csv(resp +5, &events[count]) == 0) {
                count++;
            }
        } else {
            return -1;
        }
    }

    return -1;
}

int ipc_update(const IpcChannel *chan, const Event *updated) {
    if (chan == NULL || updated == NULL || chan->to_child_fd < 0 || chan->from_child_fd < 0) {
        return -1;
    }

    Event copy = *updated;
    event_clean_field(copy.date);
    event_clean_field(copy.heure);
    event_clean_field(copy.titre);
    event_clean_field(copy.description);

    char csv[EVENT_LINE_MAX];
    if (event_to_csv(&copy, csv, sizeof(csv)) < 0) {
        return -1;
    }

    char req[IPC_MSG_MAX];
    int len = snprintf(req, sizeof(req), "MOD;%s", csv);
    if (len < 0 || (size_t)len >= sizeof(req)) {
        return -1;
    }

    if (send_line(chan->to_child_fd, req) < 0) {
        return -1;
    }

    char resp[IPC_MSG_MAX];
    if (read_line_fd(chan->from_child_fd, resp, sizeof(resp)) != 1) {
        return -1;
    }

    if (strcmp(resp, "OK\n") == 0) {
        return 0;
    }
    if (strcmp(resp, "NOTFOUND\n") == 0) {
        return 1;
    }
    return -1;
}

int ipc_delete(const IpcChannel *chan, int id) {
    if (chan == NULL || chan->to_child_fd < 0 || chan->from_child_fd < 0) {
        return -1;
    }

    char req[IPC_MSG_MAX];
    int len = snprintf(req, sizeof(req), "DEL;%d\n", id);
    if (len < 0 || (size_t)len >= sizeof(req)) {
        return -1;
    }

    if (send_line(chan->to_child_fd, req) < 0) {
        return -1;
    }

    char resp[IPC_MSG_MAX];
    if (read_line_fd(chan->from_child_fd, resp, sizeof(resp)) != 1) {
        return -1;
    }

    if (strcmp(resp, "OK\n") == 0) {
        return 0;
    }
    if (strcmp(resp, "NOTFOUND\n") == 0) {
        return 1;
    }
    return -1;
}