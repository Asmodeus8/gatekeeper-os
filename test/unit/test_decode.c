#include "unity.h"
#include "wiegand_decode.h"

static u64 set_parity(u64 raw, unsigned n, unsigned pbit, unsigned from, unsigned to, int odd)
{
    unsigned ones = 0;
    for (unsigned i = from; i <= to; i++)
        if (i != pbit) ones += wg_bit(raw, n, i);
    unsigned want = odd ? !(ones & 1u) : (ones & 1u);
    u64 mask = (u64)1 << (n - 1 - pbit);
    return want ? raw | mask : raw & ~mask;
}

static u64 h10301(unsigned facility, unsigned number)
{
    u64 raw = ((u64)facility << 17) | ((u64)number << 1);
    raw = set_parity(raw, 26, 0, 0, 12, 0);
    return set_parity(raw, 26, 25, 13, 25, 1);
}

static u64 h10306(unsigned facility, unsigned number)
{
    u64 raw = ((u64)facility << 17) | ((u64)number << 1);
    raw = set_parity(raw, 34, 0, 0, 16, 0);
    return set_parity(raw, 34, 33, 17, 33, 1);
}

static u64 h10302(u64 number)
{
    u64 raw = number << 1;
    raw = set_parity(raw, 37, 0, 0, 18, 0);
    return set_parity(raw, 37, 36, 18, 36, 1);
}

static void test_26_bit_known_card(void)
{
    struct wg_card c;
    TEST_ASSERT_EQUAL(WG_OK, wg_decode(0x2020002ull, 26, &c));
    TEST_ASSERT_EQUAL_UINT32(1, c.facility);
    TEST_ASSERT_EQUAL_UINT64(1, c.number);
    TEST_ASSERT_EQUAL(WG_OK, wg_decode(h10301(44, 31008), 26, &c));
    TEST_ASSERT_EQUAL_UINT32(44, c.facility);
    TEST_ASSERT_EQUAL_UINT64(31008, c.number);
    TEST_ASSERT_EQUAL_UINT(26, c.bits);
}

static void test_26_bit_extremes(void)
{
    struct wg_card c;
    TEST_ASSERT_EQUAL(WG_OK, wg_decode(h10301(0, 0), 26, &c));
    TEST_ASSERT_EQUAL(WG_OK, wg_decode(h10301(255, 65535), 26, &c));
    TEST_ASSERT_EQUAL_UINT32(255, c.facility);
    TEST_ASSERT_EQUAL_UINT64(65535, c.number);
}

static void test_every_single_bit_flip_is_caught(void)
{
    struct wg_card c;
    u64 good = h10301(123, 4567);
    for (unsigned i = 0; i < 26; i++) TEST_ASSERT_EQUAL(WG_ERR_PARITY, wg_decode(good ^ ((u64)1 << i), 26, &c));
}

static void test_34_bit(void)
{
    struct wg_card c;
    TEST_ASSERT_EQUAL(WG_OK, wg_decode(h10306(4321, 60000), 34, &c));
    TEST_ASSERT_EQUAL_UINT32(4321, c.facility);
    TEST_ASSERT_EQUAL_UINT64(60000, c.number);
    TEST_ASSERT_EQUAL(WG_ERR_PARITY, wg_decode(h10306(4321, 60000) ^ 4, 34, &c));
}

static void test_37_bit(void)
{
    struct wg_card c;
    u64 n = 0x5A5A5A5A5ull & (((u64)1 << 35) - 1);
    TEST_ASSERT_EQUAL(WG_OK, wg_decode(h10302(n), 37, &c));
    TEST_ASSERT_EQUAL_UINT64(n, c.number);
    TEST_ASSERT_EQUAL_UINT32(0, c.facility);
}

static void test_unknown_lengths(void)
{
    struct wg_card c;
    TEST_ASSERT_EQUAL(WG_ERR_LENGTH, wg_decode(0, 0, &c));
    TEST_ASSERT_EQUAL(WG_ERR_LENGTH, wg_decode(h10301(1, 2) >> 1, 25, &c));
    TEST_ASSERT_EQUAL(WG_ERR_LENGTH, wg_decode(0x3FFFFFF, 27, &c));
    TEST_ASSERT_EQUAL(WG_ERR_LENGTH, wg_decode(~(u64)0, 65, &c));
}

void run_decode_tests(void)
{
    RUN_TEST(test_26_bit_known_card);
    RUN_TEST(test_26_bit_extremes);
    RUN_TEST(test_every_single_bit_flip_is_caught);
    RUN_TEST(test_34_bit);
    RUN_TEST(test_37_bit);
    RUN_TEST(test_unknown_lengths);
}
