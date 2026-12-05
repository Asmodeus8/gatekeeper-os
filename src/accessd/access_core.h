#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    uint32_t facility;
    uint64_t number;
    char name[48];
} card_t;

typedef struct {
    card_t *cards;
    size_t n;
    size_t cap;
} allowlist_t;

typedef enum {
    EV_NONE,
    EV_GRANTED,
    EV_DENIED,
    EV_LOCKED_OUT,
    EV_DOOR_FORCED,
    EV_DOOR_HELD,
    EV_DOOR_CLOSED,
} access_event_t;

typedef struct {
    uint32_t unlock_ms;
    uint32_t held_ms;
    uint32_t lockout_after;
    uint32_t lockout_window_ms;
    uint32_t lockout_ms;
} access_cfg_t;

#define ACCESS_MAX_DENIALS 16

typedef struct {
    access_cfg_t cfg;
    bool unlocked;
    uint32_t unlock_until;
    bool door_open;
    uint32_t opened_at;
    bool held_reported;
    uint32_t denials[ACCESS_MAX_DENIALS];
    uint32_t n_denials;
    bool locked_out;
    uint32_t lockout_until;
} access_t;

void allowlist_init(allowlist_t *a);
void allowlist_free(allowlist_t *a);
int allowlist_load(allowlist_t *a, FILE *f);
const card_t *allowlist_find(const allowlist_t *a, uint32_t facility, uint64_t number);

int parse_reader_line(const char *line, unsigned *bits, uint32_t *facility, uint64_t *number);

void access_init(access_t *s, const access_cfg_t *cfg);
access_event_t access_card(access_t *s, const allowlist_t *a, uint32_t facility, uint64_t number, uint32_t now,
                           const card_t **who);
access_event_t access_door(access_t *s, bool open, uint32_t now);
access_event_t access_tick(access_t *s, uint32_t now);
const char *access_event_name(access_event_t e);
