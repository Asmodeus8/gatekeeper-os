#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <gpiod.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "access_core.h"

typedef struct {
    char reader[256];
    char gpiochip[256];
    unsigned relay_line;
    unsigned door_line;
    int door_open_level;
    bool door_pull_up;
    bool relay_active_low;
    char cards[256];
    char cards_default[256];
    char events[256];
    access_cfg_t access;
} config_t;

static volatile sig_atomic_t reload = 1;
static volatile sig_atomic_t stop;

static void on_hup(int sig)
{
    (void)sig;
    reload = 1;
}

static void on_term(int sig)
{
    (void)sig;
    stop = 1;
}

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

static void notify(const char *msg)
{
    const char *path = getenv("NOTIFY_SOCKET");
    if (!path || (path[0] != '/' && path[0] != '@')) return;
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    size_t len = strlen(path);
    if (len >= sizeof addr.sun_path) return;
    memcpy(addr.sun_path, path, len);
    if (addr.sun_path[0] == '@') addr.sun_path[0] = 0;
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&addr,
           (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len));
    close(fd);
}

static void set_defaults(config_t *c)
{
    memset(c, 0, sizeof *c);
    snprintf(c->reader, sizeof c->reader, "/dev/wiegand0");
    snprintf(c->gpiochip, sizeof c->gpiochip, "/dev/gpiochip0");
    c->relay_line = 17;
    c->door_line = 27;
    c->door_open_level = 1;
    c->door_pull_up = true;
    snprintf(c->cards, sizeof c->cards, "/data/access/cards.conf");
    snprintf(c->cards_default, sizeof c->cards_default, "/etc/gatekeeper/cards.conf");
    snprintf(c->events, sizeof c->events, "/data/access/events.csv");
    c->access = (access_cfg_t){.unlock_ms = 5000,
                               .held_ms = 30000,
                               .lockout_after = 5,
                               .lockout_window_ms = 60000,
                               .lockout_ms = 30000};
}

static int load_config(const char *path, config_t *c)
{
    FILE *f = fopen(path, "r");
    if (!f) return errno == ENOENT ? 0 : -1;
    char line[320], key[64], val[256];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || sscanf(line, " %63[^= ] = %255s", key, val) != 2) continue;
        unsigned long n = strtoul(val, NULL, 10);
        if (!strcmp(key, "reader")) snprintf(c->reader, sizeof c->reader, "%s", val);
        else if (!strcmp(key, "gpiochip")) snprintf(c->gpiochip, sizeof c->gpiochip, "%s", val);
        else if (!strcmp(key, "relay_line")) c->relay_line = (unsigned)n;
        else if (!strcmp(key, "relay_active_low")) c->relay_active_low = n != 0;
        else if (!strcmp(key, "door_line")) c->door_line = (unsigned)n;
        else if (!strcmp(key, "door_open_level")) c->door_open_level = (int)n;
        else if (!strcmp(key, "door_pull_up")) c->door_pull_up = n != 0;
        else if (!strcmp(key, "cards")) snprintf(c->cards, sizeof c->cards, "%s", val);
        else if (!strcmp(key, "events")) snprintf(c->events, sizeof c->events, "%s", val);
        else if (!strcmp(key, "unlock_s")) c->access.unlock_ms = (uint32_t)(n * 1000);
        else if (!strcmp(key, "held_open_s")) c->access.held_ms = (uint32_t)(n * 1000);
        else if (!strcmp(key, "lockout_after")) c->access.lockout_after = (uint32_t)n;
        else if (!strcmp(key, "lockout_window_s")) c->access.lockout_window_ms = (uint32_t)(n * 1000);
        else if (!strcmp(key, "lockout_s")) c->access.lockout_ms = (uint32_t)(n * 1000);
        else fprintf(stderr, "accessd: unknown setting %s\n", key);
    }
    fclose(f);
    return 0;
}

static struct gpiod_chip *open_chip(const char *spec)
{
    if (strncmp(spec, "label:", 6) != 0) return gpiod_chip_open(spec);
    glob_t g;
    if (glob("/dev/gpiochip*", 0, NULL, &g) != 0) return NULL;
    struct gpiod_chip *found = NULL;
    for (size_t i = 0; i < g.gl_pathc && !found; i++) {
        struct gpiod_chip *chip = gpiod_chip_open(g.gl_pathv[i]);
        if (!chip) continue;
        struct gpiod_chip_info *info = gpiod_chip_get_info(chip);
        if (info && !strcmp(gpiod_chip_info_get_label(info), spec + 6)) found = chip;
        if (info) gpiod_chip_info_free(info);
        if (!found) gpiod_chip_close(chip);
    }
    globfree(&g);
    return found;
}

static struct gpiod_line_request *request_line(struct gpiod_chip *chip, unsigned offset, bool output, bool flag)
{
    struct gpiod_line_settings *s = gpiod_line_settings_new();
    struct gpiod_line_config *lc = gpiod_line_config_new();
    struct gpiod_request_config *rc = gpiod_request_config_new();
    struct gpiod_line_request *req = NULL;
    if (s && lc && rc) {
        if (output) {
            gpiod_line_settings_set_direction(s, GPIOD_LINE_DIRECTION_OUTPUT);
            gpiod_line_settings_set_active_low(s, flag);
            gpiod_line_settings_set_output_value(s, GPIOD_LINE_VALUE_INACTIVE);
        } else {
            gpiod_line_settings_set_direction(s, GPIOD_LINE_DIRECTION_INPUT);
            if (flag) gpiod_line_settings_set_bias(s, GPIOD_LINE_BIAS_PULL_UP);
        }
        gpiod_request_config_set_consumer(rc, output ? "door-strike" : "door-contact");
        if (gpiod_line_config_add_line_settings(lc, &offset, 1, s) == 0) req = gpiod_chip_request_lines(chip, rc, lc);
    }
    gpiod_request_config_free(rc);
    gpiod_line_config_free(lc);
    gpiod_line_settings_free(s);
    return req;
}

static void copy_default_cards(const config_t *c)
{
    if (access(c->cards, F_OK) == 0) return;
    char dir[256];
    snprintf(dir, sizeof dir, "%s", c->cards);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        mkdir(dir, 0750);
    }
    FILE *in = fopen(c->cards_default, "r");
    FILE *out = in ? fopen(c->cards, "w") : NULL;
    char buf[512];
    size_t n;
    while (in && out && (n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, out);
    if (out) fclose(out);
    if (in) fclose(in);
}

static void log_event(const config_t *c, access_event_t ev, uint32_t facility, uint64_t number, const card_t *who)
{
    time_t t = time(NULL);
    struct tm tm;
    char stamp[32];
    gmtime_r(&t, &tm);
    strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", &tm);
    const char *name = who ? who->name : "";
    if (ev == EV_GRANTED || ev == EV_DENIED || ev == EV_LOCKED_OUT)
        printf("accessd: %s card %" PRIu32 ":%" PRIu64 " %s\n", access_event_name(ev), facility, number, name);
    else
        printf("accessd: %s\n", access_event_name(ev));
    fflush(stdout);
    FILE *f = fopen(c->events, "a");
    if (!f) return;
    if (ev == EV_GRANTED || ev == EV_DENIED || ev == EV_LOCKED_OUT)
        fprintf(f, "%s,%s,%" PRIu32 ",%" PRIu64 ",%s\n", stamp, access_event_name(ev), facility, number, name);
    else
        fprintf(f, "%s,%s,,,\n", stamp, access_event_name(ev));
    fclose(f);
}

int main(int argc, char **argv)
{
    config_t cfg;
    set_defaults(&cfg);
    const char *cfg_path = argc > 1 ? argv[1] : "/etc/gatekeeper/accessd.conf";
    if (load_config(cfg_path, &cfg) != 0) {
        perror(cfg_path);
        return 1;
    }

    signal(SIGHUP, on_hup);
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);

    int reader = open(cfg.reader, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (reader < 0) {
        perror(cfg.reader);
        return 1;
    }
    struct gpiod_chip *chip = open_chip(cfg.gpiochip);
    if (!chip) {
        fprintf(stderr, "accessd: cannot open gpio chip %s\n", cfg.gpiochip);
        return 1;
    }
    struct gpiod_line_request *relay = request_line(chip, cfg.relay_line, true, cfg.relay_active_low);
    struct gpiod_line_request *door = request_line(chip, cfg.door_line, false, cfg.door_pull_up);
    if (!relay || !door) {
        perror("accessd: gpio lines");
        return 1;
    }

    allowlist_t cards;
    allowlist_init(&cards);
    access_t state;
    access_init(&state, &cfg.access);
    copy_default_cards(&cfg);

    char buf[256];
    size_t used = 0;
    uint32_t last_ping = 0;
    bool relay_on = false;
    notify("READY=1");
    printf("accessd: ready, reader %s, gpio %s\n", cfg.reader, cfg.gpiochip);
    fflush(stdout);

    while (!stop) {
        if (reload) {
            reload = 0;
            FILE *f = fopen(cfg.cards, "r");
            int n = f ? allowlist_load(&cards, f) : -1;
            if (f) fclose(f);
            if (n >= 0) printf("accessd: %d cards loaded\n", n);
            else fprintf(stderr, "accessd: %s not loaded (%d), keeping %zu cards\n", cfg.cards, n, cards.n);
            fflush(stdout);
        }

        struct pollfd p = {.fd = reader, .events = POLLIN};
        int r = poll(&p, 1, 50);
        uint32_t now = now_ms();
        if (r > 0 && (p.revents & POLLIN)) {
            ssize_t got = read(reader, buf + used, sizeof buf - 1 - used);
            if (got > 0) used += (size_t)got;
            char *nl;
            while ((nl = memchr(buf, '\n', used))) {
                *nl = 0;
                unsigned bits;
                uint32_t facility;
                uint64_t number;
                if (parse_reader_line(buf, &bits, &facility, &number) == 0) {
                    const card_t *who;
                    access_event_t ev = access_card(&state, &cards, facility, number, now, &who);
                    log_event(&cfg, ev, facility, number, who);
                }
                size_t rest = used - (size_t)(nl + 1 - buf);
                memmove(buf, nl + 1, rest);
                used = rest;
            }
            if (used == sizeof buf - 1) used = 0;
        }

        enum gpiod_line_value v = gpiod_line_request_get_value(door, cfg.door_line);
        if (v != GPIOD_LINE_VALUE_ERROR) {
            bool open = (v == GPIOD_LINE_VALUE_ACTIVE) == (cfg.door_open_level == 1);
            access_event_t ev = access_door(&state, open, now);
            if (ev != EV_NONE) log_event(&cfg, ev, 0, 0, NULL);
        }
        access_event_t ev = access_tick(&state, now);
        if (ev != EV_NONE) log_event(&cfg, ev, 0, 0, NULL);

        if (state.unlocked != relay_on) {
            relay_on = state.unlocked;
            gpiod_line_request_set_value(relay, cfg.relay_line,
                                         relay_on ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
            printf("accessd: door %s\n", relay_on ? "unlocked" : "locked");
            fflush(stdout);
        }
        if (now - last_ping >= 1000) {
            last_ping = now;
            notify("WATCHDOG=1");
        }
    }

    gpiod_line_request_set_value(relay, cfg.relay_line, GPIOD_LINE_VALUE_INACTIVE);
    notify("STOPPING=1");
    gpiod_line_request_release(relay);
    gpiod_line_request_release(door);
    gpiod_chip_close(chip);
    allowlist_free(&cards);
    close(reader);
    return 0;
}
