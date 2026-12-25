// ae::NavaDecoder (backends/nava) end to end: render a real .nava from
// musicAudioCreator/examples through the engine's Decoder seam and assert
// properties of the result. Built and registered with ctest ONLY when CMake
// option AE_NAVA_DIR points at a musicAudioCreator checkout.
//
//   - format sane (rate, 2 channels, 24-bit packed), duration > 0
//   - the raw renderer output (nava_render, doubles) has no NaN/Inf and
//     |peak| <= 1.0 (+tolerance); the decoder's int24 output is checked too,
//     because the decoder clamps and would mask an out-of-range renderer
//   - two independent decodes give identical bytes (determinism)
//   - seekMs lands on exactly the bytes a sequential decode has at that frame
//   - read() returns -1 at the end and stays there
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>

#include "nava_decoder.h"
#include "nava/nava_c.h"

#ifndef NAVA_EXAMPLE
#error "NAVA_EXAMPLE must name a .nava file"
#endif

static int g_fail = 0, g_checks = 0;
#define CHECK(c, ...) do { ++g_checks; if (!(c)) { ++g_fail; \
    std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const int kRate = 48000;

static bool decodeAll(std::vector<uint8_t>& out, ae::AudioFormat* fmt, int64_t* durMs) {
    int fd = ::open(NAVA_EXAMPLE, O_RDONLY);
    if (fd < 0) return false;
    ae::NavaDecoder d;
    bool ok = d.open(fd, 0, -1);
    ::close(fd);   // the decoder dup()s: it must outlive our fd
    if (!ok) return false;
    ae::AudioFormat sink; sink.sampleRate = kRate; sink.channels = 2; sink.bitDepth = 24; sink.subslotBytes = 3;
    d.onOutputFormat(sink);
    if (fmt) *fmt = d.format();
    if (durMs) *durMs = d.durationMs();
    uint8_t buf[65536];
    for (;;) {
        int n = d.read(buf, sizeof buf);
        if (n == -1) break;
        if (n < -1) return false;
        out.insert(out.end(), buf, buf + n);
    }
    // EOF is sticky
    if (d.read(buf, sizeof buf) != -1) return false;
    d.close();
    return true;
}

static int32_t s24(const uint8_t* p) {
    int32_t v = p[0] | (p[1] << 8) | (p[2] << 16);
    return (v & 0x800000) ? v - 0x1000000 : v;
}

int main() {
    std::printf("[1] decode %s at %d Hz\n", NAVA_EXAMPLE, kRate);
    std::vector<uint8_t> a, b;
    ae::AudioFormat fmt; int64_t durMs = -1;
    CHECK(decodeAll(a, &fmt, &durMs), "first decode failed");
    CHECK(fmt.sampleRate == kRate, "rate %d", fmt.sampleRate);
    CHECK(fmt.channels == 2, "channels %d", fmt.channels);
    CHECK(fmt.bitDepth == 24 && fmt.subslotBytes == 3 && !fmt.isFloat && !fmt.isDsd, "format fields");
    CHECK(durMs > 0 && durMs < 3600 * 1000, "duration %lld ms", (long long)durMs);
    const size_t frames = a.size() / 6;
    CHECK(a.size() % 6 == 0 && frames > 0, "total frames %zu", frames);
    const int64_t expectFrames = (int64_t)((uint64_t)durMs * kRate / 1000);
    CHECK(::llabs((int64_t)frames - expectFrames) <= kRate / 1000 + 1, "frames %zu vs duration %lld", frames, (long long)expectFrames);

    std::printf("[2] int24 output in range, not silent\n");
    int32_t peak = 0;
    for (size_t i = 0; i + 2 < a.size(); i += 3) { int32_t v = std::abs(s24(&a[i])); if (v > peak) peak = v; }
    CHECK(peak > 0, "decoded stream is digital silence");
    CHECK(peak <= 8388607, "int24 peak %d", peak);

    std::printf("[3] raw renderer: no NaN/Inf, peak <= 1.0\n");
    {
        FILE* f = std::fopen(NAVA_EXAMPLE, "rb");
        std::vector<char> txt; char tmp[65536]; size_t n;
        while (f && (n = std::fread(tmp, 1, sizeof tmp, f)) > 0) txt.insert(txt.end(), tmp, tmp + n);
        if (f) std::fclose(f);
        char err[256] = {0};
        nava_doc* doc = nava_open(txt.data(), txt.size(), err, sizeof err);
        CHECK(doc != nullptr, "nava_open: %s", err);
        if (doc) {
            uint64_t total = nava_duration_frames(doc, kRate);
            CHECK(total == frames, "nava_duration_frames %llu vs decoded %zu", (unsigned long long)total, frames);
            std::vector<double> buf(2 * 4096);
            double rawPeak = 0; uint64_t bad = 0;
            for (uint64_t pos = 0; pos < total; pos += 4096) {
                uint64_t c = total - pos < 4096 ? total - pos : 4096;
                nava_render(doc, kRate, pos, c, buf.data());
                for (uint64_t i = 0; i < 2 * c; i++) {
                    if (!std::isfinite(buf[i])) { bad++; continue; }
                    if (std::fabs(buf[i]) > rawPeak) rawPeak = std::fabs(buf[i]);
                }
            }
            nava_close(doc);
            std::printf("    raw peak %.9f, non-finite %llu\n", rawPeak, (unsigned long long)bad);
            CHECK(bad == 0, "%llu non-finite samples", (unsigned long long)bad);
            CHECK(rawPeak <= 1.0 + 1e-9, "raw peak %.12f > 1.0", rawPeak);
        }
    }

    std::printf("[4] determinism: second decode is byte-identical\n");
    CHECK(decodeAll(b, nullptr, nullptr), "second decode failed");
    CHECK(a == b, "two decodes differ (%zu vs %zu bytes)", a.size(), b.size());

    std::printf("[5] seekMs lands on the sequential bytes\n");
    {
        int fd = ::open(NAVA_EXAMPLE, O_RDONLY);
        ae::NavaDecoder d;
        bool ok = d.open(fd, 0, -1); ::close(fd);
        CHECK(ok, "reopen");
        if (ok) {
            ae::AudioFormat sink; sink.sampleRate = kRate; sink.channels = 2; sink.bitDepth = 24; sink.subslotBytes = 3;
            d.onOutputFormat(sink);
            for (int64_t ms : {int64_t(0), durMs / 3, durMs / 2, durMs - 50}) {
                CHECK(d.seekMs(ms), "seekMs(%lld) refused", (long long)ms);
                uint8_t buf[6 * 512];
                int n = d.read(buf, sizeof buf);
                const size_t off = (size_t)((uint64_t)ms * kRate / 1000) * 6;
                CHECK(n > 0 && off + (size_t)n <= a.size() && std::memcmp(buf, &a[off], (size_t)n) == 0,
                      "bytes after seekMs(%lld) differ from sequential decode (n=%d)", (long long)ms, n);
            }
            CHECK(d.seekMs(durMs + 100000) && d.read(nullptr, 0) == -1, "seek past the end must give EOF");
            CHECK(d.seekMs(-5), "negative seek clamps to 0");
            d.close();
        }
    }

    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
