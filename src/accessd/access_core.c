#include "access_core.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

static bool due(uint32_t now, uint32_t at)
{
    return (int32_t)(now - at) >= 0;
}

void allowlist_init(allowlist_t *a)
{
    memset(a, 0, sizeof *a);
}

void allowlist_free(allowlist_t *a)
{
    free(a->cards);
    allowlist_init(a);
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static int parse_card(char *s, card_t *c)
{
    char *end;
    memset(c, 0, sizeof *c);
    unsigned long long first = strtoull(s, &end, 10);
    if (end == s) return -1;
    if (*end == ':') {
        if (first > UINT32_MAX) return -1;
        c->facility = (uint32_t)first;
        s = end + 1;
        c->number = strtoull(s, &end, 10);
        if (end == s) return -1;
    } else {
        c->number = first;
    }
    if (*end && !isspace((unsigned char)*end)) return -1;
    snprintf(c->name, sizeof c->name, "%s", trim(end));
    return 0;
}

int allowlist_load(allowlist_t *a, FILE *f)
{
    allowlist_t next;
    allowlist_init(&next);
    char line[256];
    int lineno = 0;
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        card_t c;
        if (parse_card(s, &c) != 0) {
            allowlist_free(&next);
            return -lineno;
        }
        if (next.n == next.cap) {
            size_t cap = next.cap ? next.cap * 2 : 16;
            card_t *grown = realloc(next.cards, cap * sizeof *grown);
            if (!grown) {
                allowlist_free(&next);
                return -lineno;
            }
            next.cards = grown;
            next.cap = cap;
        }
        next.cards[next.n++] = c;
    }
    allowlist_free(a);
    *a = next;
    return (int)a->n;
}

const card_t *allowlist_find(const allowlist_t *a, uint32_t facility, uint64_t number)
{
    for (size_t i = 0; i < a->n; i++) {
        if (a->cards[i].facility == facility && a->cards[i].number == number) return &a->cards[i];
    }
    return NULL;
}

int parse_reader_line(const char *line, unsigned *bits, uint32_t *facility, uint64_t *number)
{
    unsigned long long n;
    unsigned f;
    if (sscanf(line, "%u %u %llu", bits, &f, &n) != 3) return -1;
    *facility = f;
    *number = n;
    return 0;
}

void access_init(access_t *s, const access_cfg_t *cfg)
{
    memset(s, 0, sizeof *s);
    s->cfg = *cfg;
    if (s->cfg.lockout_after > ACCESS_MAX_DENIALS) s->cfg.lockout_after = ACCESS_MAX_DENIALS;
}

static uint32_t recent_denials(access_t *s, uint32_t now)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < s->n_denials; i++) {
        if (now - s->denials[i] < s->cfg.lockout_window_ms) s->denials[kept++] = s->denials[i];
    }
    s->n_denials = kept;
    return kept;
}

access_event_t access_card(access_t *s, const allowlist_t *a, uint32_t facility, uint64_t number, uint32_t now,
                           const card_t **who)
{
    *who = allowlist_find(a, facility, number);
    if (s->locked_out) {
        if (!due(now, s->lockout_until)) return EV_LOCKED_OUT;
        s->locked_out = false;
        s->n_denials = 0;
    }
    if (*who) {
        s->unlocked = true;
        s->unlock_until = now + s->cfg.unlock_ms;
        s->n_denials = 0;
        return EV_GRANTED;
    }
    recent_denials(s, now);
    if (s->n_denials == ACCESS_MAX_DENIALS) {
        memmove(s->denials, s->denials + 1, (ACCESS_MAX_DENIALS - 1) * sizeof s->denials[0]);
        s->n_denials--;
    }
    s->denials[s->n_denials++] = now;
    if (s->cfg.lockout_after && s->n_denials >= s->cfg.lockout_after) {
        s->locked_out = true;
        s->lockout_until = now + s->cfg.lockout_ms;
        s->unlocked = false;
        return EV_LOCKED_OUT;
    }
    return EV_DENIED;
}

access_event_t access_door(access_t *s, bool open, uint32_t now)
{
    if (open && !s->door_open) {
        s->door_open = true;
        s->opened_at = now;
        s->held_reported = false;
        return s->unlocked ? EV_NONE : EV_DOOR_FORCED;
    }
    if (!open && s->door_open) {
        s->door_open = false;
        return s->held_reported ? EV_DOOR_CLOSED : EV_NONE;
    }
    return EV_NONE;
}

access_event_t access_tick(access_t *s, uint32_t now)
{
    if (s->unlocked && due(now, s->unlock_until)) s->unlocked = false;
    if (s->door_open && !s->held_reported && now - s->opened_at >= s->cfg.held_ms) {
        s->held_reported = true;
        return EV_DOOR_HELD;
    }
    return EV_NONE;
}

const char *access_event_name(access_event_t e)
{
    static const char *names[] = {"none", "granted", "denied", "locked-out", "door-forced", "door-held",
                                  "door-closed"};
    return (unsigned)e < sizeof names / sizeof names[0] ? names[e] : "?";
}
