#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../acbre_engine.h"
#include "../acbre_future_modules.h"

#ifdef ACBRE_ALLOC_PROBE
extern "C" {
void* __real_malloc(size_t size);
void __real_free(void* ptr);
void* __real_calloc(size_t count, size_t size);
void* __real_realloc(void* ptr, size_t size);
}
static volatile uint64_t g_allocCount = 0;
static volatile uint64_t g_freeCount = 0;
static volatile bool g_trackAllocations = false;

extern "C" void* __wrap_malloc(size_t size) {
    if (g_trackAllocations) g_allocCount++;
    return __real_malloc(size);
}
extern "C" void __wrap_free(void* ptr) {
    if (g_trackAllocations) g_freeCount++;
    __real_free(ptr);
}
extern "C" void* __wrap_calloc(size_t count, size_t size) {
    if (g_trackAllocations) g_allocCount++;
    return __real_calloc(count, size);
}
extern "C" void* __wrap_realloc(void* ptr, size_t size) {
    if (g_trackAllocations) g_allocCount++;
    return __real_realloc(ptr, size);
}
void* operator new(size_t size) {
    if (g_trackAllocations) g_allocCount++;
    void* p = __real_malloc(size);
    if (p == nullptr) std::abort();
    return p;
}
void operator delete(void* ptr) noexcept {
    if (g_trackAllocations) g_freeCount++;
    __real_free(ptr);
}
void operator delete(void* ptr, size_t) noexcept {
    if (g_trackAllocations) g_freeCount++;
    __real_free(ptr);
}
#endif

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        g_checks++;                                                          \
        if (!(cond)) {                                                       \
            g_failures++;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

#define CHECK_STATUS(expr, expected)                                         \
    do {                                                                     \
        g_checks++;                                                          \
        acbre::AcbreStatus got_ = (expr);                                    \
        if (got_ != (expected)) {                                            \
            g_failures++;                                                    \
            std::printf("FAIL %s:%d: %s => %s, expected %s\n",               \
                        __FILE__, __LINE__, #expr,                           \
                        acbre::statusToString(got_),                         \
                        acbre::statusToString(expected));                    \
        }                                                                    \
    } while (0)

uint32_t bits(float value) {
    uint32_t u = 0;
    std::memcpy(&u, &value, sizeof(u));
    return u;
}

float fromBits(uint32_t u) {
    float value = 0.0f;
    std::memcpy(&value, &u, sizeof(value));
    return value;
}

constexpr size_t kMaxFrames = 2048;
using Buffer = std::array<float, kMaxFrames>;

void fillPattern(Buffer& b, size_t frames, float seed) {
    for (size_t i = 0; i < frames; i++) {
        const float v = (static_cast<float>(i) - 37.0f) * 0.0013f * seed;
        b[i] = v;
    }
    if (frames > 0) b[0] = 0.0f;
    if (frames > 1) b[1] = -0.0f;
    if (frames > 2) b[2] = 1.0f;
    if (frames > 3) b[3] = -1.0f;
    if (frames > 4) b[4] = 0.999999f;
    if (frames > 5) b[5] = -0.999999f;
}

bool sameBits(const Buffer& a, const Buffer& b, size_t frames) {
    for (size_t i = 0; i < frames; i++) {
        if (bits(a[i]) != bits(b[i])) return false;
    }
    return true;
}

acbre::AcbrePrepareParams makeParams(uint32_t fs, uint32_t maxFrames) {
    acbre::AcbrePrepareParams p;
    p.sampleRate = fs;
    p.maxFrames = maxFrames;
    p.channels = 2u;
    p.sampleFormat = acbre::AcbreSampleFormat::Float32;
    return p;
}

acbre::AcbreProcessContext makeContext(uint32_t fs, uint32_t frames) {
    acbre::AcbreProcessContext c;
    c.sampleRate = fs;
    c.frames = frames;
    c.channels = 2u;
    c.sampleFormat = acbre::AcbreSampleFormat::Float32;
    c.bufferLayout = acbre::AcbreBufferLayout::Deinterleaved;
    c.flags = acbre::ACBRE_PROCESS_FLAG_NONE;
    return c;
}

void testDefaultsAndConfig() {
    acbre::AcbreConfig d = acbre::defaultConfig();
    CHECK(d.amount == 0.0f);
    CHECK(d.depth == 0.5f);
    CHECK(d.punch == 0.5f);
    CHECK(d.harmonics == 0.5f);
    CHECK_STATUS(acbre::validateConfig(d), acbre::AcbreStatus::OK);

    acbre::AcbreConfig c = d;
    c.amount = fromBits(0x7fc00001u); // quiet NaN
    CHECK_STATUS(acbre::validateConfig(c), acbre::AcbreStatus::INVALID_ARGUMENT);
    c = d;
    c.depth = fromBits(0x7f800000u); // +inf
    CHECK_STATUS(acbre::validateConfig(c), acbre::AcbreStatus::INVALID_ARGUMENT);
    c = d;
    c.punch = fromBits(0xff800000u); // -inf
    CHECK_STATUS(acbre::validateConfig(c), acbre::AcbreStatus::INVALID_ARGUMENT);
    c = d;
    c.harmonics = -0.0001f;
    CHECK_STATUS(acbre::validateConfig(c), acbre::AcbreStatus::INVALID_ARGUMENT);
    c = d;
    c.amount = 1.0001f;
    CHECK_STATUS(acbre::validateConfig(c), acbre::AcbreStatus::INVALID_ARGUMENT);
    c = d;
    c.amount = 1.0f;
    c.depth = 0.0f;
    c.punch = 1.0f;
    c.harmonics = 0.0f;
    CHECK_STATUS(acbre::validateConfig(c), acbre::AcbreStatus::OK);

    acbre::AcbreEngine engine;
    CHECK(engine.state() == acbre::AcbreState::Uninitialized);
    CHECK_STATUS(engine.setConfig(c), acbre::AcbreStatus::NOT_INITIALIZED);
    CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
    const acbre::AcbreConfig initial = engine.config();
    CHECK(initial.amount == 0.0f && initial.depth == 0.5f &&
          initial.punch == 0.5f && initial.harmonics == 0.5f);

    acbre::AcbreConfig next;
    next.amount = 0.2f;
    next.depth = 0.3f;
    next.punch = 0.4f;
    next.harmonics = 0.5f;
    CHECK_STATUS(engine.setConfig(next), acbre::AcbreStatus::OK);
    const acbre::AcbreConfig stored = engine.config();
    CHECK(stored.amount == 0.2f && stored.depth == 0.3f &&
          stored.punch == 0.4f && stored.harmonics == 0.5f);
    CHECK(engine.diagnostics().configUpdates == 1u);

    acbre::AcbreConfig bad = next;
    bad.amount = fromBits(0x7f800001u); // signaling NaN
    CHECK_STATUS(engine.setConfig(bad), acbre::AcbreStatus::INVALID_ARGUMENT);
    const acbre::AcbreConfig unchanged = engine.config();
    CHECK(unchanged.amount == 0.2f && unchanged.depth == 0.3f &&
          unchanged.punch == 0.4f && unchanged.harmonics == 0.5f);
    CHECK(engine.diagnostics().configUpdates == 1u);
    CHECK(engine.state() == acbre::AcbreState::Initialized);
}

void testLifecycle() {
    acbre::AcbreEngine engine;
    Buffer l{}, r{}, outL{}, outR{};
    fillPattern(l, 64, 1.0f);
    fillPattern(r, 64, -1.0f);
    acbre::AcbreProcessContext ctx = makeContext(48000, 64);

    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::NOT_INITIALIZED);
    CHECK_STATUS(engine.prepare(makeParams(48000, 1024)), acbre::AcbreStatus::NOT_INITIALIZED);
    CHECK_STATUS(engine.reset(), acbre::AcbreStatus::NOT_INITIALIZED);

    CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
    CHECK(engine.state() == acbre::AcbreState::Initialized);
    CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
    CHECK(engine.state() == acbre::AcbreState::Initialized);

    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::NOT_PREPARED);

    CHECK_STATUS(engine.prepare(makeParams(48000, 1024)), acbre::AcbreStatus::OK);
    CHECK(engine.state() == acbre::AcbreState::Prepared);
    CHECK_STATUS(engine.prepare(makeParams(96000, 512)), acbre::AcbreStatus::OK);
    CHECK(engine.state() == acbre::AcbreState::Prepared);
    CHECK(engine.diagnostics().preparedSampleRate == 96000u);
    CHECK(engine.diagnostics().preparedMaxFrames == 512u);

    // Invalid prepare must keep the previous valid prepared state.
    CHECK_STATUS(engine.prepare(makeParams(0, 512)), acbre::AcbreStatus::INVALID_ARGUMENT);
    CHECK(engine.state() == acbre::AcbreState::Prepared);
    CHECK(engine.diagnostics().preparedSampleRate == 96000u);

    CHECK_STATUS(engine.prepare(makeParams(48000, 1024)), acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.reset(), acbre::AcbreStatus::OK);
    CHECK(engine.config().depth == 0.5f);

    CHECK_STATUS(engine.release(), acbre::AcbreStatus::OK);
    CHECK(engine.state() == acbre::AcbreState::Uninitialized);
    CHECK_STATUS(engine.release(), acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::NOT_INITIALIZED);
    CHECK_STATUS(engine.setConfig(acbre::defaultConfig()), acbre::AcbreStatus::NOT_INITIALIZED);
    CHECK_STATUS(engine.reset(), acbre::AcbreStatus::NOT_INITIALIZED);
    CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.prepare(makeParams(48000, 1024)), acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::OK);
}

void testPrepareValidation() {
    acbre::AcbreEngine engine;
    CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);

    acbre::AcbrePrepareParams p = makeParams(48000, 1024);
    p.channels = 0u;
    CHECK_STATUS(engine.prepare(p), acbre::AcbreStatus::UNSUPPORTED_CHANNELS);
    p.channels = 1u;
    CHECK_STATUS(engine.prepare(p), acbre::AcbreStatus::UNSUPPORTED_CHANNELS);
    p.channels = 3u;
    CHECK_STATUS(engine.prepare(p), acbre::AcbreStatus::UNSUPPORTED_CHANNELS);
    p.channels = 2u;

    p.sampleFormat = static_cast<acbre::AcbreSampleFormat>(1u);
    CHECK_STATUS(engine.prepare(p), acbre::AcbreStatus::UNSUPPORTED_FORMAT);
    p.sampleFormat = acbre::AcbreSampleFormat::Float32;

    p.sampleRate = 0u;
    CHECK_STATUS(engine.prepare(p), acbre::AcbreStatus::INVALID_ARGUMENT);
    p.sampleRate = 7999u;
    CHECK_STATUS(engine.prepare(p), acbre::AcbreStatus::INVALID_ARGUMENT);
    p.sampleRate = 384001u;
    CHECK_STATUS(engine.prepare(p), acbre::AcbreStatus::INVALID_ARGUMENT);
    p.sampleRate = 48000u;

    p.maxFrames = 0u;
    CHECK_STATUS(engine.prepare(p), acbre::AcbreStatus::INVALID_ARGUMENT);
    p.maxFrames = 1048577u;
    CHECK_STATUS(engine.prepare(p), acbre::AcbreStatus::INVALID_ARGUMENT);
    CHECK(engine.state() == acbre::AcbreState::Initialized);
}

void testBypassSizesAndRates() {
    const uint32_t rates[] = {44100u, 48000u, 88200u, 96000u};
    const size_t sizes[] = {1u, 7u, 32u, 33u, 64u, 128u, 256u, 480u, 512u, 1024u};

    for (uint32_t fs : rates) {
        acbre::AcbreEngine engine;
        CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
        CHECK_STATUS(engine.prepare(makeParams(fs, 1024u)), acbre::AcbreStatus::OK);

        for (size_t frames : sizes) {
            Buffer inL{}, inR{}, outL{}, outR{}, refL{}, refR{};
            fillPattern(inL, frames, 1.0f);
            fillPattern(inR, frames, -0.75f);
            refL = inL;
            refR = inR;
            for (size_t i = 0; i < kMaxFrames; i++) {
                outL[i] = fromBits(0x7fc00001u);
                outR[i] = fromBits(0x7f800001u);
            }
            acbre::AcbreProcessContext ctx = makeContext(fs, static_cast<uint32_t>(frames));

            CHECK_STATUS(engine.process(ctx, inL.data(), inR.data(), outL.data(), outR.data()),
                         acbre::AcbreStatus::OK);
            CHECK(sameBits(inL, refL, frames));
            CHECK(sameBits(inR, refR, frames));
            CHECK(sameBits(outL, refL, frames));
            CHECK(sameBits(outR, refR, frames));

            // In-place
            CHECK_STATUS(engine.process(ctx, inL.data(), inR.data(), inL.data(), inR.data()),
                         acbre::AcbreStatus::OK);
            CHECK(sameBits(inL, refL, frames));
            CHECK(sameBits(inR, refR, frames));

            // Partial in-place: left in-place, right out-of-place.
            Buffer partialR{};
            CHECK_STATUS(engine.process(ctx, inL.data(), inR.data(), inL.data(), partialR.data()),
                         acbre::AcbreStatus::OK);
            CHECK(sameBits(inL, refL, frames));
            CHECK(sameBits(partialR, refR, frames));
        }
    }
}

void testSpecialValues() {
    const uint32_t patterns[] = {
        0x00000000u, // +0
        0x80000000u, // -0
        0x3f800000u, // +1
        0xbf800000u, // -1
        0x3f7fffffu, // next below +1
        0xbf7fffffu, // next above -1
        0x00000001u, // min subnormal
        0x80000001u, // -min subnormal
        0x007fffffu, // max subnormal
        0x807fffffu, // -max subnormal
        0x00800000u, // min normal
        0x80800000u, // -min normal
        0x7f7fffffu, // max finite
        0xff7fffffu, // -max finite
        0x7f800000u, // +inf
        0xff800000u, // -inf
        0x7fc00001u, // quiet NaN with payload
        0xffc12345u, // negative quiet NaN with payload
        0x7fa12345u, // quiet NaN with payload
        0x7f800001u  // signaling NaN
    };
    constexpr size_t count = sizeof(patterns) / sizeof(patterns[0]);

    for (uint32_t fs : {44100u, 48000u, 88200u, 96000u}) {
        acbre::AcbreEngine engine;
        CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
        CHECK_STATUS(engine.prepare(makeParams(fs, 64u)), acbre::AcbreStatus::OK);

        Buffer inL{}, inR{}, outL{}, outR{};
        for (size_t i = 0; i < count; i++) {
            inL[i] = fromBits(patterns[i]);
            inR[i] = fromBits(patterns[(i + 3u) % count]);
        }
        const Buffer refL = inL;
        const Buffer refR = inR;
        for (size_t i = 0; i < kMaxFrames; i++) {
            outL[i] = 0.5f;
            outR[i] = -0.5f;
        }
        acbre::AcbreProcessContext ctx = makeContext(fs, static_cast<uint32_t>(count));

        CHECK_STATUS(engine.process(ctx, inL.data(), inR.data(), outL.data(), outR.data()),
                     acbre::AcbreStatus::OK);
        CHECK(sameBits(outL, refL, count));
        CHECK(sameBits(outR, refR, count));

        CHECK_STATUS(engine.process(ctx, inL.data(), inR.data(), inL.data(), inR.data()),
                     acbre::AcbreStatus::OK);
        CHECK(sameBits(inL, refL, count));
        CHECK(sameBits(inR, refR, count));
    }
}

void testProcessValidation() {
    acbre::AcbreEngine engine;
    CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.prepare(makeParams(48000, 256u)), acbre::AcbreStatus::OK);

    Buffer l{}, r{}, outL{}, outR{};
    fillPattern(l, 256, 1.0f);
    fillPattern(r, 256, 1.0f);

    acbre::AcbreProcessContext ctx = makeContext(48000, 64);

    // Zero frames: valid no-op even with null buffers.
    acbre::AcbreProcessContext zero = makeContext(48000, 0);
    CHECK_STATUS(engine.process(zero, nullptr, nullptr, nullptr, nullptr), acbre::AcbreStatus::OK);

    // Null pointers with frames > 0.
    CHECK_STATUS(engine.process(ctx, nullptr, r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::BUFFER_ERROR);
    CHECK_STATUS(engine.process(ctx, l.data(), nullptr, outL.data(), outR.data()),
                 acbre::AcbreStatus::BUFFER_ERROR);
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), nullptr, outR.data()),
                 acbre::AcbreStatus::BUFFER_ERROR);
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), outL.data(), nullptr),
                 acbre::AcbreStatus::BUFFER_ERROR);

    // Frames above prepared maximum.
    acbre::AcbreProcessContext tooLarge = makeContext(48000, 257);
    CHECK_STATUS(engine.process(tooLarge, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::BUFFER_ERROR);

    // Context validation.
    acbre::AcbreProcessContext bad = ctx;
    bad.channels = 1;
    CHECK_STATUS(engine.process(bad, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::UNSUPPORTED_CHANNELS);
    bad = ctx;
    bad.channels = 3;
    CHECK_STATUS(engine.process(bad, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::UNSUPPORTED_CHANNELS);
    bad = ctx;
    bad.sampleFormat = static_cast<acbre::AcbreSampleFormat>(1u);
    CHECK_STATUS(engine.process(bad, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::UNSUPPORTED_FORMAT);
    bad = ctx;
    bad.bufferLayout = static_cast<acbre::AcbreBufferLayout>(1u);
    CHECK_STATUS(engine.process(bad, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::UNSUPPORTED_FORMAT);
    bad = ctx;
    bad.flags = 1u;
    CHECK_STATUS(engine.process(bad, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::INVALID_ARGUMENT);
    bad = ctx;
    bad.sampleRate = 0u;
    CHECK_STATUS(engine.process(bad, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::INVALID_ARGUMENT);
    bad = ctx;
    bad.sampleRate = 44100u;
    CHECK_STATUS(engine.process(bad, l.data(), r.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::INVALID_ARGUMENT);

    // Output buffers must not overlap each other.
    Buffer alias{};
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), alias.data(), alias.data() + 1),
                 acbre::AcbreStatus::BUFFER_ERROR);

    // Input and output ranges may not partially overlap.
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), l.data() + 1, outR.data()),
                 acbre::AcbreStatus::BUFFER_ERROR);
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), outL.data(), r.data() + 1),
                 acbre::AcbreStatus::BUFFER_ERROR);

    // Same input channel feeding both outputs is allowed.
    CHECK_STATUS(engine.process(ctx, l.data(), l.data(), outL.data(), outR.data()),
                 acbre::AcbreStatus::OK);
    CHECK(sameBits(outL, l, 64));
    CHECK(sameBits(outR, l, 64));
}

void testDiagnostics() {
    acbre::AcbreEngine engine;
    CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.prepare(makeParams(48000, 128u)), acbre::AcbreStatus::OK);
    Buffer l{}, r{}, oL{}, oR{};
    acbre::AcbreProcessContext ctx = makeContext(48000, 64);
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), oL.data(), oR.data()),
                 acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.process(ctx, l.data(), r.data(), l.data(), r.data()),
                 acbre::AcbreStatus::OK);
    const acbre::AcbreDiagnostics d = engine.diagnostics();
    CHECK(d.processCalls == 2u);
    CHECK(d.framesProcessed == 128u);
    CHECK(d.bypassedFrames == 128u);
    CHECK(d.lastStatus == acbre::AcbreStatus::OK);
    CHECK(d.state == acbre::AcbreState::Prepared);
    CHECK(d.preparedSampleRate == 48000u);
    CHECK(d.preparedMaxFrames == 128u);
}

void testProcessDoesNotAllocate() {
#ifdef ACBRE_ALLOC_PROBE
    acbre::AcbreEngine engine;
    CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.prepare(makeParams(48000, 1024u)), acbre::AcbreStatus::OK);
    Buffer l{}, r{}, oL{}, oR{};
    fillPattern(l, 1024, 1.0f);
    fillPattern(r, 1024, 1.0f);
    acbre::AcbreProcessContext ctx = makeContext(48000, 1024);

    g_allocCount = 0;
    g_freeCount = 0;
    g_trackAllocations = true;
    for (int i = 0; i < 2000; i++) {
        acbre::AcbreStatus s1 = engine.process(ctx, l.data(), r.data(), oL.data(), oR.data());
        acbre::AcbreStatus s2 = engine.process(ctx, l.data(), r.data(), l.data(), r.data());
        if (s1 != acbre::AcbreStatus::OK || s2 != acbre::AcbreStatus::OK) {
            g_trackAllocations = false;
            CHECK(false);
            return;
        }
    }
    g_trackAllocations = false;
    CHECK(g_allocCount == 0u);
    CHECK(g_freeCount == 0u);
#else
    std::printf("INFO allocation probe not compiled in this build\n");
#endif
}

void testConfigSnapshot() {
    acbre::AcbreEngine engine;
    CHECK_STATUS(engine.initialize(), acbre::AcbreStatus::OK);
    CHECK_STATUS(engine.prepare(makeParams(48000, 64)), acbre::AcbreStatus::OK);
    acbre::AcbreConfig c = acbre::defaultConfig();
    c.amount = 0.25f;
    c.depth = 0.75f;
    c.punch = 0.1f;
    c.harmonics = 0.9f;
    CHECK_STATUS(engine.setConfig(c), acbre::AcbreStatus::OK);
    const acbre::AcbreConfig got = engine.config();
    CHECK(got.amount == 0.25f && got.depth == 0.75f &&
          got.punch == 0.1f && got.harmonics == 0.9f);
    CHECK(engine.diagnostics().configUpdates == 1u);
}

void testFutureTaxonomy() {
    CHECK(static_cast<uint32_t>(acbre::AcbreModule::BassEventIntelligence) == 0u);
    CHECK(static_cast<uint32_t>(acbre::AcbreModule::OutputIntegrityManager) == 7u);
    CHECK(acbre::AcbreContributionKind::ReinforceWaveform !=
          acbre::AcbreContributionKind::SinusoidalVoice);
}

} // namespace

int main() {
    testDefaultsAndConfig();
    testLifecycle();
    testPrepareValidation();
    testBypassSizesAndRates();
    testSpecialValues();
    testProcessValidation();
    testDiagnostics();
    testProcessDoesNotAllocate();
    testConfigSnapshot();
    testFutureTaxonomy();

    std::printf("ACBRE skeleton tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
