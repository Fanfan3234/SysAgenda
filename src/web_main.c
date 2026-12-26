#define _POSIX_C_SOURCE 200809L

#include "ipc.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define DEFAULT_AGENDA_FILE "data/agenda.csv"
#define INDEX_HTML_PATH "web/index.html"
#define WEB_PORT 8080
#define WEB_MAX_EVENTS 256
#define REQ_BUF_SIZE 16384
#define JSON_BUF_SIZE 131072
#define HTML_MAX_SIZE 262144

static volatile sig_atomic_t g_running = 1;

static void handle_stop(int sig) {
    (void)sig;
    g_running = 0;
}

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

static void send_http_response(int client_fd, const char *status,
                               const char *content_type,
                               const char *body, size_t body_len) {
    char header[256];
    int hlen = snprintf(header, sizeof(header),
                        "HTTP/1.1 %s\r\n"
                        "Content-Type: %s\r\n"
                        "Content-Length: %zu\r\n"
                        "Connection: close\r\n\r\n",
                        status, content_type, body_len);
    if (hlen < 0 || (size_t)hlen >= sizeof(header)) {
        return;
    }
    write_all(client_fd, header, (size_t)hlen);
    if (body_len > 0) {
        write_all(client_fd, body, body_len);
    }
}

static void send_http_text(int client_fd, const char *status,
                           const char *content_type, const char *body) {
    send_http_response(client_fd, status, content_type, body, strlen(body));
}

static void send_json_error(int client_fd, const char *status, const char *msg) {
    char resp[256];
    snprintf(resp, sizeof(resp), "{\"error\":\"%s\"}", msg);
    send_http_text(client_fd, status, "application/json; charset=utf-8", resp);
}

static int append_str(char *out, size_t out_size, size_t *pos, const char *s) {
    size_t len = strlen(s);
    if (len >= out_size - *pos) {
        return -1;
    }
    memcpy(out + *pos, s, len);
    *pos += len;
    out[*pos] = '\0';
    return 0;
}

static int append_json_string(char *out, size_t out_size, size_t *pos, const char *s) {
    if (append_str(out, out_size, pos, "\"") < 0) {
        return -1;
    }

    for (size_t i = 0; s[i] != '\0'; i++) {
        unsigned char c = (unsigned char)s[i];
        const char *esc = NULL;

        if (c == '"') {
            esc = "\\\"";
        } else if (c == '\\') {
            esc = "\\\\";
        } else if (c == '\n') {
            esc = "\\n";
        } else if (c == '\r') {
            esc = "\\r";
        } else if (c == '\t') {
            esc = "\\t";
        } else if (c < 0x20) {
            continue;
        }

        if (esc != NULL) {
            if (append_str(out, out_size, pos, esc) < 0) {
                return -1;
            }
        } else {
            if (*pos + 1 >= out_size) {
                return -1;
            }
            out[(*pos)++] = (char)c;
            out[*pos] = '\0';
        }
    }

    return append_str(out, out_size, pos, "\"");
}

static int build_events_json(const IpcChannel *chan, char *out, size_t out_size) {
    Event events[WEB_MAX_EVENTS];
    int count = ipc_list(chan, events, WEB_MAX_EVENTS);
    if (count < 0) {
        return -1;
    }

    size_t pos = 0;
    out[0] = '\0';
    if (append_str(out, out_size, &pos, "[") < 0) {
        return -1;
    }

    for (int i = 0; i < count; i++) {
        if (i > 0 && append_str(out, out_size, &pos, ",") < 0) {
            return -1;
        }

        int n = snprintf(out + pos, out_size - pos, "{\"id\":%d,\"date\":", events[i].id);
        if (n < 0 || (size_t)n >= out_size - pos) {
            return -1;
        }
        pos += (size_t)n;

        if (append_json_string(out, out_size, &pos, events[i].date) < 0 ||
            append_str(out, out_size, &pos, ",\"heure\":") < 0 ||
            append_json_string(out, out_size, &pos, events[i].heure) < 0 ||
            append_str(out, out_size, &pos, ",\"titre\":") < 0 ||
            append_json_string(out, out_size, &pos, events[i].titre) < 0 ||
            append_str(out, out_size, &pos, ",\"description\":") < 0 ||
            append_json_string(out, out_size, &pos, events[i].description) < 0 ||
            append_str(out, out_size, &pos, "}") < 0) {
            return -1;
        }
    }

    return append_str(out, out_size, &pos, "]");
}

static int is_digits(const char *s, size_t start, size_t len) {
    for (size_t i = start; i < start + len; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
    }
    return 1;
}

static int is_leap_year(int year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static int days_in_month(int year, int month) {
    static const int days[13] = {
        0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    if (month < 1 || month > 12) {
        return 0;
    }
    if (month == 2 && is_leap_year(year)) {
        return 29;
    }
    return days[month];
}

static int is_valid_date(const char *s) {
    if (s == NULL || strlen(s) != 10 || s[4] != '-' || s[7] != '-') {
        return 0;
    }
    if (!is_digits(s, 0, 4) || !is_digits(s, 5, 2) || !is_digits(s, 8, 2)) {
        return 0;
    }
    int year = (s[0] - '0') * 1000 + (s[1] - '0') * 100 +
               (s[2] - '0') * 10 + (s[3] - '0');
    int month = (s[5] - '0') * 10 + (s[6] - '0');
    int day = (s[8] - '0') * 10 + (s[9] - '0');
    int max_day = days_in_month(year, month);
    return (year >= 1900 && year <= 2100 && day >= 1 && day <= max_day);
}

static int is_valid_time(const char *s) {
    if (s == NULL || strlen(s) != 5 || s[2] != ':') {
        return 0;
    }
    if (!is_digits(s, 0, 2) || !is_digits(s, 3, 2)) {
        return 0;
    }
    int hour = (s[0] - '0') * 10 + (s[1] - '0');
    int min = (s[3] - '0') * 10 + (s[4] - '0');
    return (hour <= 23 && min <= 59);
}

static int is_blank(const char *s) {
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') {
            return 0;
        }
    }
    return 1;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static void url_decode(const char *src, size_t src_len, char *out, size_t out_size) {
    if (out_size == 0) {
        return;
    }
    size_t i = 0;
    size_t j = 0;

    while (i < src_len && j < out_size - 1) {
        if (src[i] == '+') {
            out[j++] = ' ';
            i++;
        } else if (src[i] == '%' && i + 2 < src_len) {
            int hi = hex_val(src[i + 1]);
            int lo = hex_val(src[i + 2]);
            if (hi >= 0 && lo >= 0) {
                unsigned char ch = (unsigned char)((hi << 4) | lo);
                if (ch != '\0') {
                    out[j++] = (char)ch;
                }
                i += 3;
            } else {
                out[j++] = src[i++];
            }
        } else {
            out[j++] = src[i++];
        }
    }
    out[j] = '\0';
}

static int form_get_field(const char *body, const char *key,
                          char *out, size_t out_size) {
    size_t key_len = strlen(key);
    const char *p = body;

    while (*p != '\0') {
        const char *amp = strchr(p, '&');
        size_t pair_len = (amp != NULL) ? (size_t)(amp - p) : strlen(p);
        if (pair_len > key_len &&
            strncmp(p, key, key_len) == 0 &&
            p[key_len] == '=') {
            const char *val = p + key_len + 1;
            size_t val_len = pair_len - key_len - 1;
            url_decode(val, val_len, out, out_size);
            return 0;
        }
        if (amp == NULL) {
            break;
        }
        p = amp + 1;
    }
    return -1;
}

static int parse_event_from_body(const char *body, Event *ev, const char **err_msg) {
    memset(ev, 0, sizeof(*ev));

    if (form_get_field(body, "date", ev->date, sizeof(ev->date)) < 0 ||
        !is_valid_date(ev->date)) {
        *err_msg = "Date invalide (format attendu : AAAA-MM-JJ).";
        return -1;
    }
    if (form_get_field(body, "heure", ev->heure, sizeof(ev->heure)) < 0 ||
        !is_valid_time(ev->heure)) {
        *err_msg = "Heure invalide (format attendu : HH:MM).";
        return -1;
    }
    if (form_get_field(body, "titre", ev->titre, sizeof(ev->titre)) < 0 ||
        is_blank(ev->titre)) {
        *err_msg = "Le titre est obligatoire.";
        return -1;
    }
    if (form_get_field(body, "description", ev->description, sizeof(ev->description)) < 0) {
        ev->description[0] = '\0';
    }
    return 0;
}

static int parse_event_id(const char *path) {
    const char *prefix = "/api/events/";
    size_t plen = strlen(prefix);
    if (strncmp(path, prefix, plen) != 0) {
        return -1;
    }
    const char *num = path + plen;
    if (num[0] == '\0') {
        return -1;
    }
    for (size_t i = 0; num[i] != '\0'; i++) {
        if (num[i] < '0' || num[i] > '9') {
            return -1;
        }
    }
    errno = 0;
    char *endptr = NULL;
    long val = strtol(num, &endptr, 10);
    if (errno != 0 || endptr == num || *endptr != '\0' || val <= 0 || val > INT_MAX) {
        return -1;
    }
    return (int)val;
}

static long parse_content_length(const char *headers, size_t headers_len) {
    const char *p = headers;
    const char *end = headers + headers_len;

    while (p < end) {
        const char *line_end = memchr(p, '\n', (size_t)(end - p));
        size_t line_len = (line_end != NULL) ? (size_t)(line_end - p) : (size_t)(end - p);

        if (line_len >= 15 && strncasecmp(p, "Content-Length:", 15) == 0) {
            const char *val = p + 15;
            while (val < p + line_len && (*val == ' ' || *val == '\t')) {
                val++;
            }
            size_t num_len = (size_t)((p + line_len) - val);
            while (num_len > 0 &&
                   (val[num_len - 1] == '\r' || val[num_len - 1] == ' ' || val[num_len - 1] == '\t')) {
                num_len--;
            }
            char num_buf[32];
            if (num_len == 0 || num_len >= sizeof(num_buf)) {
                return -1;
            }
            memcpy(num_buf, val, num_len);
            num_buf[num_len] = '\0';

            errno = 0;
            char *endptr = NULL;
            long v = strtol(num_buf, &endptr, 10);
            if (errno != 0 || endptr == num_buf || *endptr != '\0' || v < 0) {
                return -1;
            }
            return v;
        }

        if (line_end == NULL) {
            break;
        }
        p = line_end + 1;
    }
    return 0;
}

static int read_http_request(int client_fd, char *buf, size_t buf_size, char **body_out) {
    size_t total = 0;
    char *header_end = NULL;

    while (header_end == NULL) {
        if (total >= buf_size - 1) {
            return -413;
        }
        ssize_t n = read(client_fd, buf + total, buf_size - 1 - total);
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
        buf[total] = '\0';
        header_end = strstr(buf, "\r\n\r\n");
    }

    size_t header_len = (size_t)(header_end - buf) + 4;
    long cl = parse_content_length(buf, header_len);
    if (cl < 0) {
        return -400;
    }
    size_t content_len = (size_t)cl;
    if (content_len >= buf_size || header_len >= buf_size - content_len) {
        return -413;
    }

    while (total < header_len + content_len) {
        ssize_t n = read(client_fd, buf + total, (header_len + content_len) - total);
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

    buf[total] = '\0';
    *body_out = buf + header_len;
    return 0;
}

static int serve_html_file(int client_fd, const char *filepath) {
    int fd = open(filepath, O_RDONLY);
    if (fd < 0) {
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size > HTML_MAX_SIZE) {
        close(fd);
        return -1;
    }

    size_t size = (size_t)st.st_size;
    char *content = malloc(size + 1);
    if (content == NULL) {
        close(fd);
        return -1;
    }

    size_t total = 0;
    while (total < size) {
        ssize_t n = read(fd, content + total, size - total);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            free(content);
            close(fd);
            return -1;
        }
        if (n == 0) {
            break;
        }
        total += (size_t)n;
    }
    close(fd);
    content[total] = '\0';

    send_http_response(client_fd, "200 OK", "text/html; charset=utf-8", content, total);
    free(content);
    return 0;
}

static void handle_client(int client_fd, const IpcChannel *chan) {
    static char req[REQ_BUF_SIZE];
    char *body = NULL;

    int r = read_http_request(client_fd, req, sizeof(req), &body);
    if (r == -413) {
        send_json_error(client_fd, "413 Payload Too Large", "Requete trop volumineuse.");
        return;
    }
    if (r == -400) {
        send_json_error(client_fd, "400 Bad Request", "En-tetes HTTP invalides.");
        return;
    }
    if (r < 0) {
        return;
    }

    char method[16];
    char path[256];
    if (sscanf(req, "%15s %255s", method, path) != 2) {
        send_json_error(client_fd, "400 Bad Request", "Ligne de requete invalide.");
        return;
    }

    char *q = strchr(path, '?');
    if (q != NULL) {
        *q = '\0';
    }

    if (strcmp(method, "GET") == 0 && (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0)) {
        if (serve_html_file(client_fd, INDEX_HTML_PATH) < 0) {
            send_http_text(client_fd, "404 Not Found", "text/plain; charset=utf-8",
                           "Fichier web/index.html introuvable. Lancez ./sysagenda-web depuis la racine du projet.\n");
        }
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/favicon.ico") == 0) {
        send_http_response(client_fd, "204 No Content", "text/plain", "", 0);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/events") == 0) {
        static char json[JSON_BUF_SIZE];
        if (build_events_json(chan, json, sizeof(json)) < 0) {
            send_json_error(client_fd, "500 Internal Server Error", "Erreur IPC lors de la lecture.");
            return;
        }
        send_http_text(client_fd, "200 OK", "application/json; charset=utf-8", json);
        return;
    }

    if (strcmp(method, "POST") == 0 && strcmp(path, "/api/events") == 0) {
        Event ev;
        const char *err = NULL;
        if (parse_event_from_body(body, &ev, &err) < 0) {
            send_json_error(client_fd, "400 Bad Request", err);
            return;
        }
        if (ipc_add(chan, &ev) < 0) {
            send_json_error(client_fd, "500 Internal Server Error", "Erreur IPC lors de l'ajout.");
            return;
        }
        char resp[64];
        snprintf(resp, sizeof(resp), "{\"id\":%d}", ev.id);
        send_http_text(client_fd, "201 Created", "application/json; charset=utf-8", resp);
        return;
    }

    if (strcmp(method, "PUT") == 0 && strncmp(path, "/api/events/", 12) == 0) {
        int id = parse_event_id(path);
        if (id < 0) {
            send_json_error(client_fd, "400 Bad Request", "Identifiant invalide.");
            return;
        }
        Event ev;
        const char *err = NULL;
        if (parse_event_from_body(body, &ev, &err) < 0) {
            send_json_error(client_fd, "400 Bad Request", err);
            return;
        }
        ev.id = id;
        int res = ipc_update(chan, &ev);
        if (res == 0) {
            send_http_text(client_fd, "200 OK", "application/json; charset=utf-8", "{\"ok\":true}");
        } else if (res == 1) {
            send_json_error(client_fd, "404 Not Found", "Evenement introuvable.");
        } else {
            send_json_error(client_fd, "500 Internal Server Error", "Erreur IPC lors de la modification.");
        }
        return;
    }

    if (strcmp(method, "DELETE") == 0 && strncmp(path, "/api/events/", 12) == 0) {
        int id = parse_event_id(path);
        if (id < 0) {
            send_json_error(client_fd, "400 Bad Request", "Identifiant invalide.");
            return;
        }
        int res = ipc_delete(chan, id);
        if (res == 0) {
            send_http_text(client_fd, "200 OK", "application/json; charset=utf-8", "{\"ok\":true}");
        } else if (res == 1) {
            send_json_error(client_fd, "404 Not Found", "Evenement introuvable.");
        } else {
            send_json_error(client_fd, "500 Internal Server Error", "Erreur IPC lors de la suppression.");
        }
        return;
    }

    send_json_error(client_fd, "404 Not Found", "Route introuvable.");
}

int main(int argc, char **argv) {
    const char *agenda_path = (argc > 1) ? argv[1] : DEFAULT_AGENDA_FILE;

    if (argc <= 1 && mkdir("data", 0755) < 0 && errno != EEXIST) {
        perror("mkdir data");
        return 1;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_stop;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    IpcChannel chan;
    if (ipc_start(&chan, agenda_path) < 0) {
        fprintf(stderr, "Erreur : impossible de demarrer le processus fils.\n");
        return 1;
    }

    if (ipc_ping(&chan) < 0) {
        fprintf(stderr, "Erreur : le processus fils ne repond pas.\n");
        ipc_stop(&chan);
        return 1;
    }

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket");
        ipc_stop(&chan);
        return 1;
    }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(WEB_PORT);

    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(server_fd);
        ipc_stop(&chan);
        return 1;
    }

    if (listen(server_fd, 16) < 0) {
        perror("listen");
        close(server_fd);
        ipc_stop(&chan);
        return 1;
    }

    printf("SysAgenda Web actif : http://127.0.0.1:%d\n", WEB_PORT);
    printf("Fichier agenda : %s (Ctrl+C pour arreter)\n", agenda_path);
    fflush(stdout);

    while (g_running) {
        int client_fd = accept(server_fd, NULL, NULL);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("accept");
            break;
        }

        struct timeval tv;
        tv.tv_sec = 3;
        tv.tv_usec = 0;
        setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        handle_client(client_fd, &chan);
        close(client_fd);
    }

    close(server_fd);
    ipc_stop(&chan);
    printf("\nArret propre effectue.\n");
    return 0;
}