#include "signal/frame.hpp"
#include <cstdio>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

int main() {
    // Bytes and bits
    Frame a(std::vector<uint8_t>{0x01, 0x02, 0xFF});
    CHECK(a.getsize() == 3);
    a.setbit(0, 7, true);
    CHECK(a[0] == 0x81);

    // Copying must not share memory
    Frame b = a;
    CHECK(b == a);
    b.setbyte(0, 0);
    CHECK(b != a);

    // XOR with itself gives zeros
    CHECK((a ^ a) == Frame(3));

    // Out of bounds must throw
    bool threw = false;
    try { a.getbyte(3); } catch (const std::out_of_range&) { threw = true; }
    CHECK(threw);

    // Write 10 bytes, read them back in frames of 4
    Frame ten(10);
    ten.fill(0xAB);
    CHECK(write_file("frame_test.bin", {ten}) == 10u);

    Frames frames;
    CHECK(read_file("frame_test.bin", 4, frames) == 10u);
    CHECK(frames.size() == 3 && frames[2].getsize() == 2);
    CHECK(read_file("frame_test.bin", 4, frames, true) == 10u); // padding not counted
    std::remove("frame_test.bin");

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}