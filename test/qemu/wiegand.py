def _with_parity(payload, n, even_span, odd_span):
    bits = [0] + payload + [0]
    e0, e1 = even_span
    o0, o1 = odd_span
    bits[0] = sum(bits[1 : e1 + 1]) % 2
    bits[n - 1] = 1 - sum(bits[o0 : n - 1]) % 2
    return "".join(str(b) for b in bits)


def _bits(value, width):
    return [(value >> (width - 1 - i)) & 1 for i in range(width)]


def h10301(facility, number):
    return _with_parity(_bits(facility, 8) + _bits(number, 16), 26, (0, 12), (13, 25))


def h10306(facility, number):
    return _with_parity(_bits(facility, 16) + _bits(number, 16), 34, (0, 16), (17, 33))


def h10302(number):
    return _with_parity(_bits(number, 35), 37, (0, 18), (18, 36))


def flip(bits, i):
    return bits[:i] + ("1" if bits[i] == "0" else "0") + bits[i + 1 :]
