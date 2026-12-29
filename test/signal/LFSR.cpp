#include "signal/LFSR.hpp"
#include <algorithm>
#include <cstdio>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define CHECK_INVALID(expr) \
    do { \
        bool threw = false; \
        try { expr; } catch (const std::invalid_argument&) { threw = true; } \
        if (!threw) { std::printf("FAIL line %d: %s did not throw\n", __LINE__, #expr); failures++; } \
    } while (0)

using Bits = std::vector<bool>;
using Taps = std::vector<std::size_t>;

int main() {
    const Bits seed = {1, 0, 0, 0};

    // 1 + x^3 + x^4, worked out by hand: repeats after 2^4 - 1 = 15 bits
    const Bits expected = {0, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 1, 1, 1, 1};
    LFSR a(4, {2, 3}, seed);
    CHECK(a.size() == 4);
    CHECK(a.generate(15) == expected);
    CHECK(a.generate(15) == expected);

    // step() and generate() give the same bits, and generate() continues where step() stopped
    LFSR b(4, {2, 3}, seed);
    CHECK(b.generate(0).empty());
    for (std::size_t i = 0; i < 5; i++) CHECK(b.step() == expected[i]);
    CHECK(b.generate(10) == Bits(expected.begin() + 5, expected.end()));

    // setSeed() restarts the sequence
    b.generate(7);
    b.setSeed(seed);
    CHECK(b.generate(15) == expected);

    // setPolynomial() changes the taps but keeps the state. 1 + x + x^4 gives another sequence
    b.setSeed(seed);
    b.setPolynomial({0, 3});
    CHECK(b.generate(15) == Bits({0, 0, 0, 1, 1, 1, 1, 0, 1, 0, 1, 1, 0, 0, 1}));

    // DVB scrambler, 1 + x^14 + x^15. The seed comes out first, then the known bytes 03 F6 08 34
    const Bits dvb_seed = {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    LFSR dvb(15, {13, 14}, dvb_seed);
    CHECK(dvb.generate(15) == Bits(dvb_seed.rbegin(), dvb_seed.rend()));
    CHECK(dvb.generate(32) == Bits({0, 0, 0, 0, 0, 0, 1, 1,  1, 1, 1, 1, 0, 1, 1, 0,
                                    0, 0, 0, 0, 1, 0, 0, 0,  0, 0, 1, 1, 0, 1, 0, 0}));

    // It repeats after 2^15 - 1 bits, 2^14 of them ones
    dvb.setSeed(dvb_seed);
    const Bits period = dvb.generate(32767);
    CHECK(std::count(period.begin(), period.end(), true) == 16384);
    CHECK(dvb.generate(32767) == period);

    // Invalid arguments
    CHECK_INVALID(LFSR(0, {0}, {}));
    CHECK_INVALID(LFSR(4, Taps{}, seed));            // no taps
    CHECK_INVALID(LFSR(4, {4}, seed));               // tap outside the register
    CHECK_INVALID(LFSR(4, {2, 3}, {1, 0, 0}));       // seed too short
    CHECK_INVALID(LFSR(4, {2, 3}, {1, 0, 0, 0, 0})); // seed too long
    CHECK_INVALID(LFSR(4, {2, 3}, {0, 0, 0, 0}));    // seed all zeros

    // A rejected change must leave the register as it was
    LFSR c(4, {2, 3}, seed);
    CHECK_INVALID(c.setPolynomial({0, 4}));
    CHECK_INVALID(c.setSeed({0, 0, 0, 0}));
    CHECK(c.generate(15) == expected);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
