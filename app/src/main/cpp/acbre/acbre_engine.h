#ifndef ACBRE_ENGINE_H
#define ACBRE_ENGINE_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include "acbre_config.h"
#include "acbre_process_context.h"
#include "acbre_status.h"

namespace acbre {

enum class AcbreState : uint32_t {
    Uninitialized = 0,
    Initialized = 1,
    Prepared = 2,
    Error = 3
};

struct AcbrePrepareParams {
    uint32_t sampleRate;
    uint32_t maxFrames;
    uint32_t channels;
    AcbreSampleFormat sampleFormat;
};

struct AcbreDiagnostics {
    uint64_t processCalls;
    uint64_t framesProcessed;
    uint64_t bypassedFrames;
    uint64_t validationErrors;
    uint64_t configUpdates;
    uint64_t activeFrames;
    uint64_t detectedEvents;
    uint32_t preparedSampleRate;
    uint32_t preparedMaxFrames;
    uint32_t lastF0MilliHz;
    uint32_t lastPeriodicityMilli;
    AcbreState state;
    AcbreStatus lastStatus;
};

// ACBRE v2.0 native engine.
//
// Implements the DSP pipeline validated by the Python reference model:
// BEI (YIN+MPM) -> DBE + HRE + SRE + FRE -> USVM + energy budget -> SIE -> OIM.
//
// Controls:
//   amount    [0,1] master mix / energy budget. amount == 0 is exact bypass
//             (bit-preserving copy), including default configuration.
//   depth     [0,1] subharmonic weight and second subharmonic enable (> 0.8).
//   punch     [0,1] transient reinforcement factor for DBE.
//   harmonics [0,1] HRE partial count (1..8), decay and frequency limit.
//
// process() is real-time safe: no heap allocation, no locks, no I/O,
// no exceptions. All DSP storage lives in the object, created before process.
// prepare()/reset()/release() are control-path calls and must not run
// concurrently with process(). setConfig() is safe to call from a control
// thread while process() runs (lock-free 32-bit atomics).
class AcbreEngine {
public:
    struct Impl;
    AcbreEngine() noexcept;
    ~AcbreEngine();

    AcbreEngine(const AcbreEngine&) = delete;
    AcbreEngine& operator=(const AcbreEngine&) = delete;

    AcbreStatus initialize() noexcept;
    AcbreStatus prepare(const AcbrePrepareParams& params) noexcept;
    AcbreStatus setConfig(const AcbreConfig& config) noexcept;
    AcbreConfig config() const noexcept;

    // In-place when inL == outL and inR == outR. Out-of-place otherwise.
    // Partial channel aliasing is supported; overlapping but non-identical
    // ranges are rejected with BUFFER_ERROR.
    AcbreStatus process(const AcbreProcessContext& context,
                        const float* inLeft,
                        const float* inRight,
                        float* outLeft,
                        float* outRight) noexcept;

    AcbreStatus reset() noexcept;
    AcbreStatus release() noexcept;
    void shutdown() noexcept;

    AcbreState state() const noexcept;
    AcbreDiagnostics diagnostics() const noexcept;

private:
    Impl* impl_;

    AcbreState state_;

    // Lock-free, real-time safe configuration publication (seqlock).
    // A single stable object lives for the whole engine lifetime.
    AcbreConfig config_;
    std::atomic<uint32_t> configSeq_;
    std::mutex configMutex_;

    // Combined lifetime and active-process state.
    // High bit: instance is open for processing.
    // Low 32 bits: number of active process() calls.
    std::atomic<uint64_t> processState_;

    uint32_t sampleRate_;
    uint32_t maxFrames_;
    uint32_t channels_;
    AcbreSampleFormat sampleFormat_;
    AcbreDiagnostics diagnostics_;

    void fail(AcbreStatus status) noexcept;
    void resetDspState() noexcept;
    void applyConfigToDsp(const AcbreConfig& config) noexcept;
    void processChunk(const float* inLeft,
                      const float* inRight,
                      float* outLeft,
                      float* outRight,
                      uint32_t frames) noexcept;
};

} // namespace acbre

#endif // ACBRE_ENGINE_H
