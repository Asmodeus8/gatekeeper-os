#include <stdio.h>
#include <string.h>

#include "access_core.h"
#include "unity.h"

static const access_cfg_t CFG = {
    .unlock_ms = 5000, .held_ms = 30000, .lockout_after = 5, .lockout_window_ms = 60000, .lockout_ms = 30000};

static allowlist_t load(const char *text)
{
    allowlist_t a;
    allowlist_init(&a);
    FILE *f = fmemopen((void *)text, strlen(text), "r");
    int n = allowlist_load(&a, f);
    fclose(f);
    TEST_ASSERT_TRUE(n >= 0);
    return a;
}

static void test_allowlist_parsing(void)
{
    allowlist_t a = load("# staff\n44:31008 Ada Obi\n\n  12:7   Musa  \n900001 Night guard\n");
    TEST_ASSERT_EQUAL(3, a.n);
    const card_t *c = allowlist_find(&a, 44, 31008);
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_EQUAL_STRING("Ada Obi", c->name);
    TEST_ASSERT_EQUAL_STRING("Musa", allowlist_find(&a, 12, 7)->name);
    TEST_ASSERT_NOT_NULL(allowlist_find(&a, 0, 900001));
    TEST_ASSERT_NULL(allowlist_find(&a, 45, 31008));
    allowlist_free(&a);
}

static void test_bad_allowlist_keeps_the_old_one(void)
{
    allowlist_t a = load("1:1 A\n");
    const char *bad = "2:2 B\nnot-a-card\n";
    FILE *f = fmemopen((void *)bad, strlen(bad), "r");
    TEST_ASSERT_EQUAL(-2, allowlist_load(&a, f));
    fclose(f);
    TEST_ASSERT_EQUAL(1, a.n);
    TEST_ASSERT_NOT_NULL(allowlist_find(&a, 1, 1));
    allowlist_free(&a);
}

static void test_reader_line(void)
{
    unsigned bits;
    uint32_t fac;
    uint64_t num;
    TEST_ASSERT_EQUAL(0, parse_reader_line("26 44 31008", &bits, &fac, &num));
    TEST_ASSERT_EQUAL_UINT(26, bits);
    TEST_ASSERT_EQUAL_UINT32(44, fac);
    TEST_ASSERT_EQUAL_UINT64(31008, num);
    TEST_ASSERT_EQUAL(-1, parse_reader_line("garbage", &bits, &fac, &num));
}

static void test_grant_unlocks_then_relocks(void)
{
    allowlist_t a = load("44:31008 Ada\n");
    access_t s;
    access_init(&s, &CFG);
    const card_t *who;
    TEST_ASSERT_EQUAL(EV_GRANTED, access_card(&s, &a, 44, 31008, 1000, &who));
    TEST_ASSERT_EQUAL_STRING("Ada", who->name);
    TEST_ASSERT_TRUE(s.unlocked);
    access_tick(&s, 5999);
    TEST_ASSERT_TRUE(s.unlocked);
    access_tick(&s, 6000);
    TEST_ASSERT_FALSE(s.unlocked);
    allowlist_free(&a);
}

static void test_denied_card_stays_locked(void)
{
    allowlist_t a = load("44:31008 Ada\n");
    access_t s;
    access_init(&s, &CFG);
    const card_t *who;
    TEST_ASSERT_EQUAL(EV_DENIED, access_card(&s, &a, 44, 31009, 1000, &who));
    TEST_ASSERT_NULL(who);
    TEST_ASSERT_FALSE(s.unlocked);
    allowlist_free(&a);
}

static void test_lockout_after_repeated_denials(void)
{
    allowlist_t a = load("44:31008 Ada\n");
    access_t s;
    access_init(&s, &CFG);
    const card_t *who;
    for (uint32_t i = 0; i < 4; i++) TEST_ASSERT_EQUAL(EV_DENIED, access_card(&s, &a, 1, i, 1000 + i * 1000, &who));
    TEST_ASSERT_EQUAL(EV_LOCKED_OUT, access_card(&s, &a, 1, 9, 5000, &who));
    TEST_ASSERT_EQUAL(EV_LOCKED_OUT, access_card(&s, &a, 44, 31008, 6000, &who));
    TEST_ASSERT_FALSE(s.unlocked);
    TEST_ASSERT_EQUAL(EV_GRANTED, access_card(&s, &a, 44, 31008, 35000, &who));
    allowlist_free(&a);
}

static void test_slow_denials_do_not_lock_out(void)
{
    allowlist_t a = load("44:31008 Ada\n");
    access_t s;
    access_init(&s, &CFG);
    const card_t *who;
    for (uint32_t i = 0; i < 10; i++)
        TEST_ASSERT_EQUAL(EV_DENIED, access_card(&s, &a, 1, i, 1000 + i * 20000, &who));
    allowlist_free(&a);
}

static void test_forced_and_held_door(void)
{
    allowlist_t a = load("44:31008 Ada\n");
    access_t s;
    access_init(&s, &CFG);
    const card_t *who;
    TEST_ASSERT_EQUAL(EV_DOOR_FORCED, access_door(&s, true, 1000));
    TEST_ASSERT_EQUAL(EV_NONE, access_door(&s, false, 2000));

    access_card(&s, &a, 44, 31008, 10000, &who);
    TEST_ASSERT_EQUAL(EV_NONE, access_door(&s, true, 11000));
    TEST_ASSERT_EQUAL(EV_NONE, access_tick(&s, 40999));
    TEST_ASSERT_EQUAL(EV_DOOR_HELD, access_tick(&s, 41000));
    TEST_ASSERT_EQUAL(EV_NONE, access_tick(&s, 50000));
    TEST_ASSERT_EQUAL(EV_DOOR_CLOSED, access_door(&s, false, 52000));
    allowlist_free(&a);
}

static void test_timer_wraparound(void)
{
    allowlist_t a = load("44:31008 Ada\n");
    access_t s;
    access_init(&s, &CFG);
    const card_t *who;
    uint32_t t0 = 0xFFFFFFFFu - 2000u;
    access_card(&s, &a, 44, 31008, t0, &who);
    access_tick(&s, t0 + 4000);
    TEST_ASSERT_TRUE(s.unlocked);
    access_tick(&s, t0 + 5000);
    TEST_ASSERT_FALSE(s.unlocked);
    allowlist_free(&a);
}

void run_access_tests(void)
{
    RUN_TEST(test_allowlist_parsing);
    RUN_TEST(test_bad_allowlist_keeps_the_old_one);
    RUN_TEST(test_reader_line);
    RUN_TEST(test_grant_unlocks_then_relocks);
    RUN_TEST(test_denied_card_stays_locked);
    RUN_TEST(test_lockout_after_repeated_denials);
    RUN_TEST(test_slow_denials_do_not_lock_out);
    RUN_TEST(test_forced_and_held_door);
    RUN_TEST(test_timer_wraparound);
}
