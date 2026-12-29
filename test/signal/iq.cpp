#include "signal/iq.hpp"
#include <cstdio>
#include <sstream>
#include <stdexcept>
#include <utility>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

using Samples = std::vector<std::complex<float>>;

// All the samples of a signal, to compare them in one go
static Samples samples(const IQ& iq) {
    Samples out;
    for (std::size_t i = 0; i < iq.getsize(); i++) out.push_back(iq.get_iq(i));
    return out;
}

#define CHECK_OUT_OF_RANGE(expr) \
    do { \
        bool threw = false; \
        try { (void)(expr); } catch (const std::out_of_range&) { threw = true; } \
        if (!threw) { std::printf("FAIL line %d: %s did not throw\n", __LINE__, #expr); failures++; } \
    } while (0)

int main() {
    const Samples abc = {{1, 2}, {3, -4}, {0.5f, 0}};
    const Samples zeros(3);

    // Constructors
    CHECK(IQ().getsize() == 0);
    CHECK(samples(IQ(3)) == zeros);
    const IQ a(abc);
    CHECK(samples(a) == abc);
    CHECK(samples(IQ(Samples(abc))) == abc);

    // Separate I and Q vectors. Different sizes give an empty signal
    const std::vector<float> i_values = {1, 3, 0.5f};
    const std::vector<float> q_values = {2, -4, 0};
    CHECK(samples(IQ(i_values, q_values)) == abc);
    CHECK(IQ(i_values, std::vector<float>{2, -4}).getsize() == 0);

    // Getters
    CHECK(a.get_iq(1) == std::complex<float>(3, -4));
    CHECK(a.get_i(1) == 3);
    CHECK(a.get_q(1) == -4);

    // Getting outside the signal throws
    CHECK_OUT_OF_RANGE(a.get_iq(3));
    CHECK_OUT_OF_RANGE(a.get_i(3));
    CHECK_OUT_OF_RANGE(a.get_q(3));
    CHECK_OUT_OF_RANGE(IQ().get_iq(0));

    // Setters: set_i and set_q must leave the other part alone
    IQ s(3);
    s.set_iq(0, 1, 2);
    s.set_iq(1, std::complex<float>(3, 4));
    s.set_i(1, 5);
    s.set_q(2, 6);
    const Samples set_result = {{1, 2}, {5, 4}, {0, 6}};
    CHECK(samples(s) == set_result);

    // Setting outside the signal does nothing
    s.set_iq(3, 9, 9);
    s.set_iq(3, std::complex<float>(9, 9));
    s.set_i(3, 9);
    s.set_q(3, 9);
    CHECK(samples(s) == set_result);
    IQ empty;
    empty.set_iq(0, 9, 9); // would crash without the bounds check
    empty.set_iq(0, std::complex<float>(9, 9));
    empty.set_i(0, 9);
    empty.set_q(0, 9);
    CHECK(empty.getsize() == 0);

    // Copying must not share memory
    IQ copy(a);
    IQ assigned;
    assigned = a;
    CHECK(samples(copy) == abc);
    CHECK(samples(assigned) == abc);
    copy.set_i(0, 9);
    assigned.set_i(0, 9);
    CHECK(samples(a) == abc);
    CHECK(IQ(IQ()).getsize() == 0);
    assigned = IQ();
    CHECK(assigned.getsize() == 0);

    // Assigning a signal to itself keeps it
    IQ self(a);
    const IQ& same = self;
    self = same;
    CHECK(samples(self) == abc);

    // Moving takes the samples and leaves the old signal empty
    IQ from(a);
    IQ moved(std::move(from));
    CHECK(samples(moved) == abc);
    CHECK(from.getsize() == 0);
    IQ move_assigned(1);
    move_assigned = std::move(moved);
    CHECK(samples(move_assigned) == abc);
    CHECK(moved.getsize() == 0);

    // clear() zeroes the samples but keeps the size
    IQ cleared(a);
    cleared.clear();
    CHECK(samples(cleared) == zeros);

    // append(), also with an empty signal and with itself
    IQ joined;
    joined.append(a);
    CHECK(samples(joined) == abc);
    joined.append(IQ());
    CHECK(samples(joined) == abc);
    joined.append(s);
    CHECK(samples(joined) == Samples({{1, 2}, {3, -4}, {0.5f, 0}, {1, 2}, {5, 4}, {0, 6}}));
    IQ twice(a);
    twice.append(twice);
    CHECK(samples(twice) == Samples({{1, 2}, {3, -4}, {0.5f, 0}, {1, 2}, {3, -4}, {0.5f, 0}}));

    // slice()
    CHECK(samples(a.slice(0, 3)) == abc);
    CHECK(samples(a.slice(1, 2)) == Samples({{3, -4}, {0.5f, 0}}));
    CHECK(a.slice(3, 0).getsize() == 0);
    CHECK_OUT_OF_RANGE(a.slice(4, 0));
    CHECK_OUT_OF_RANGE(a.slice(1, 3));
    CHECK_OUT_OF_RANGE(a.slice(1, static_cast<std::size_t>(-1))); // start + size overflows

    // print()
    std::ostringstream text;
    std::streambuf* old = std::cout.rdbuf(text.rdbuf());
    a.print();
    std::cout.rdbuf(old);
    CHECK(text.str() == "IQ signal(size: 3, data : (1,2) (3,-4) (0.5,0))\n");

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
