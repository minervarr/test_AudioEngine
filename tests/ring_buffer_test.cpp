// ae::RingBuffer (core/buffer/ring_buffer.h): the single-threaded contract and
// the degenerate capacities.
//
// dsp_null_test group 3 pins the wrap arithmetic against a frozen copy. This
// asserts the properties that must hold whatever the code looks like, and the
// corner it never visited: a capacity of 0, for which freeSpace(0,0) wrapped
// to SIZE_MAX and write() copied into a zero-size allocation. Run it under
// -fsanitize=address,undefined to make that corner visible. Header-only.
#undef NDEBUG
#include "core/buffer/ring_buffer.h"

#include <cstdio>
#include <cstdint>
#include <vector>

static int g_fail = 0, g_checks = 0;
#define CHECK(c, ...) do { ++g_checks; if (!(c)) { ++g_fail; \
    std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

using ae::RingBuffer;

static void testZeroCapacity() {
    std::printf("[1] capacity 0 is clamped: the ring always has >= 1 byte\n");
    RingBuffer rb(0);
    CHECK(rb.getCapacity() >= 1, "capacity %zu must be >= 1", rb.getCapacity());
    CHECK(rb.getFreeSpace() < rb.getCapacity(), "free %zu must be < capacity %zu (not SIZE_MAX)",
          rb.getFreeSpace(), rb.getCapacity());
    CHECK(rb.getAvailable() == 0, "empty");
    uint8_t src[16], dst[16];
    for (int i = 0; i < 16; i++) src[i] = (uint8_t)(i + 1);
    const size_t free0 = rb.getFreeSpace();
    const size_t w = rb.write(src, sizeof src);
    CHECK(w <= free0, "write returned %zu > free space %zu", w, free0);
    CHECK(w <= rb.getCapacity(), "write returned %zu > capacity", w);
    const size_t r = rb.read(dst, sizeof dst);
    CHECK(r == w, "read %zu != written %zu", r, w);
    CHECK(rb.getAvailable() == 0, "drained");
}

static void testInvariants() {
    std::printf("[2] write never exceeds free space; free < capacity; FIFO order; all small capacities\n");
    for (size_t cap : {(size_t)1, (size_t)2, (size_t)3, (size_t)7, (size_t)64, (size_t)1000}) {
        RingBuffer rb(cap);
        CHECK(rb.getCapacity() == cap, "capacity %zu kept", cap);
        uint32_t seed = 12345u + (uint32_t)cap;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
        std::vector<uint8_t> model;          // what a correct FIFO would hold
        uint8_t next = 0;
        bool ok = true;
        for (int it = 0; it < 20000 && ok; it++) {
            if (rnd() & 1) {
                const size_t len = rnd() % (cap + 3);
                std::vector<uint8_t> src(len + 1);   // +1: data() never null (memcpy(nullptr,..,0) is UB)
                for (size_t k = 0; k < len; k++) src[k] = next++;
                const size_t free0 = rb.getFreeSpace();
                const size_t w = rb.write(src.data(), len);
                if (w > free0 || w > len || free0 >= cap) { ok = false; break; }
                model.insert(model.end(), src.begin(), src.begin() + (long)w);
                next = (uint8_t)(next - (len - w));    // bytes not accepted are re-offered
            } else {
                const size_t len = rnd() % (cap + 3);
                std::vector<uint8_t> dst(len + 1);
                const size_t r = rb.read(dst.data(), len);
                if (r > len || r > model.size()) { ok = false; break; }
                for (size_t i = 0; i < r; i++) if (dst[i] != model[i]) ok = false;
                model.erase(model.begin(), model.begin() + (long)r);
            }
            if (rb.getAvailable() != model.size() || rb.getAvailable() + rb.getFreeSpace() != cap - 1) ok = false;
        }
        CHECK(ok, "capacity %zu: invariants (write<=free, FIFO, avail+free==cap-1)", cap);
        rb.clear();
        CHECK(rb.getAvailable() == 0 && rb.getFreeSpace() == cap - 1, "clear() -> empty");
    }
}

int main() {
    std::printf("=== ring_buffer_test ===\n");
    testZeroCapacity();
    testInvariants();
    std::printf("=== %s (%d checks, %d failed) ===\n", g_fail ? "FAIL" : "PASS", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
