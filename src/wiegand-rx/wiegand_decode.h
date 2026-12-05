#ifndef WIEGAND_DECODE_H
#define WIEGAND_DECODE_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdbool.h>
#include <stdint.h>
typedef uint64_t u64;
typedef uint32_t u32;
#endif

#define WG_MAX_BITS 64

enum wg_result {
	WG_OK = 0,
	WG_ERR_LENGTH = -1,
	WG_ERR_PARITY = -2,
};

struct wg_card {
	unsigned int bits;
	u32 facility;
	u64 number;
};

static inline unsigned int wg_bit(u64 raw, unsigned int n, unsigned int i)
{
	return (unsigned int)((raw >> (n - 1 - i)) & 1u);
}

static inline u64 wg_field(u64 raw, unsigned int n, unsigned int from, unsigned int len)
{
	u64 mask = len >= 64 ? ~(u64)0 : (((u64)1 << len) - 1);

	return (raw >> (n - from - len)) & mask;
}

static inline bool wg_parity_ok(u64 raw, unsigned int n, unsigned int from, unsigned int to, bool odd)
{
	unsigned int ones = 0, i;

	for (i = from; i <= to; i++)
		ones += wg_bit(raw, n, i);
	return (ones & 1u) == (odd ? 1u : 0u);
}

static inline int wg_decode(u64 raw, unsigned int n, struct wg_card *out)
{
	out->bits = n;
	switch (n) {
	case 26:
		if (!wg_parity_ok(raw, n, 0, 12, false) || !wg_parity_ok(raw, n, 13, 25, true))
			return WG_ERR_PARITY;
		out->facility = (u32)wg_field(raw, n, 1, 8);
		out->number = wg_field(raw, n, 9, 16);
		return WG_OK;
	case 34:
		if (!wg_parity_ok(raw, n, 0, 16, false) || !wg_parity_ok(raw, n, 17, 33, true))
			return WG_ERR_PARITY;
		out->facility = (u32)wg_field(raw, n, 1, 16);
		out->number = wg_field(raw, n, 17, 16);
		return WG_OK;
	case 37:
		if (!wg_parity_ok(raw, n, 0, 18, false) || !wg_parity_ok(raw, n, 18, 36, true))
			return WG_ERR_PARITY;
		out->facility = 0;
		out->number = wg_field(raw, n, 1, 35);
		return WG_OK;
	default:
		return WG_ERR_LENGTH;
	}
}

#endif
