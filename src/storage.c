#include "storage.h"

#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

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

int storage_next_id(const char *path) {
    if (path == NULL) {
        return -1;
    }

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (errno == ENOENT) {
            return 1;
        }
        return -1;
    }

    char line[EVENT_LINE_MAX];
    Event ev;
    int max_id = 0;
    int res;

    while ((res = read_line_fd(fd, line, sizeof(line))) == 1) {
        if (event_from_csv(line, &ev) == 0 && ev.id > max_id) {
            max_id = ev.id;
        }
    }

    close(fd);

    if (res < 0) {
        return -1;
    }

    return max_id + 1;
}

int storage_add(const char *path, Event *ev) {
    if (path == NULL || ev == NULL) {
        return -1;
    }

    int id = storage_next_id(path);
    if (id < 0) {
        return -1;
    }

    ev->id = id;
    event_clean_field(ev->date);
    event_clean_field(ev->heure);
    event_clean_field(ev->titre);
    event_clean_field(ev->description);

    char line[EVENT_LINE_MAX];
    if (event_to_csv(ev, line, sizeof(line)) < 0) {
        return -1;
    }

    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) {
        return -1;
    }

    int ret = write_all(fd, line, strlen(line));
    if (close(fd) < 0) {
        ret = -1;
    }

    return ret;
}

int storage_list(const char *path, Event *events, size_t max_events) {
    if (path == NULL || events == NULL) {
        return -1;
    }
    if (max_events == 0) {
        return 0;
    }

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (errno == ENOENT) {
            return 0;
        }
        return -1;
    }

    char line[EVENT_LINE_MAX];
    size_t count = 0;
    int res = 0;

    while (count < max_events && (res = read_line_fd(fd, line, sizeof(line))) == 1) {
        if (event_from_csv(line, &events[count]) == 0) {
            count++;
        }
    }

    close(fd);

    if (res < 0) {
        return -1;
    }

    return (int)count;
}

static int rewrite_agenda(const char *path, int target_id, const Event *replacement) {
    if (path == NULL) {
        return -1;
    }

    int src_fd = open(path, O_RDONLY);
    if (src_fd < 0) {
        if (errno == ENOENT) {
            return 1;
        }
        return -1;
    }

    char tmp_path[512];
    int len = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    if (len < 0 || (size_t)len >= sizeof(tmp_path)) {
        close(src_fd);
        return -1;
    }

    int tmp_fd = open(tmp_path, O_WRONLY|O_CREAT|O_TRUNC, 0644);
    if (tmp_fd < 0) {
        close(src_fd);
        return -1;
    }

    char line[EVENT_LINE_MAX];
    char out_line[EVENT_LINE_MAX];
    Event ev;
    int found = 0;
    int error = 0;
    int res = 0;

    while ((res = read_line_fd(src_fd, line, sizeof(line))) == 1) {
        if (event_from_csv(line, &ev) == 0 && ev.id == target_id) {
            found = 1;
            if (replacement == NULL) {
                continue;
            }
            Event copy = *replacement;
            copy.id = target_id;
            event_clean_field(copy.date);
            event_clean_field(copy.heure);
            event_clean_field(copy.titre);
            event_clean_field(copy.description);
            if (event_to_csv(&copy, out_line, sizeof(out_line)) < 0 ||
                write_all(tmp_fd, out_line, strlen(out_line)) < 0) {
                error = 1;
                break;
            }
        } else {
            if (write_all(tmp_fd, line, strlen(line)) < 0) {
                error = 1;
                break;
            }
        }
    }

    if (close(src_fd) < 0) {
        error = 1;
    }
    if (close(tmp_fd) < 0) {
        error = 1;
    }

    if (res < 0 || error) {
        unlink(tmp_path);
        return -1;
    }

    if (!found) {
        unlink(tmp_path);
        return 1;
    }

    if (rename(tmp_path, path) < 0) {
        unlink(tmp_path);
        return -1;
    }

    return 0;
}

int storage_update(const char *path, const Event *updated) {
    if (path == NULL || updated == NULL) {
        return -1;
    }
    return rewrite_agenda(path, updated->id, updated);
}

int storage_delete(const char *path, int id) {
    if (path == NULL) {
        return -1;
    }
    return rewrite_agenda(path, id, NULL);
}