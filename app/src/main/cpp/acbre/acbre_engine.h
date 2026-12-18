#ifndef ACBRE_ENGINE_H
#define ACBRE_ENGINE_H

#include <cstdint>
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
    uint32_t preparedSampleRate;
    uint32_t preparedMaxFrames;
    AcbreState state;
    AcbreStatus lastStatus;
};

// Native ACBRE skeleton. This phase implements exact bypass only:
// y[n] = x[n] for both channels.
//
// process() is real-time safe: no allocation, no locks, no I/O, no exceptions.
// All resources are fixed inside the object. prepare()/initialize()/release()
// are control-path calls and must not run concurrently with process().
//
// Future modules (not implemented here): BEI, DBE, HRE, SRE, FRE, USVM, SIE,
// OIM. See acbre_future_modules.h for the contribution taxonomy.
class AcbreEngine {
public:
    AcbreEngine() noexcept;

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

    AcbreState state() const noexcept;
    AcbreDiagnostics diagnostics() const noexcept;

private:
    AcbreState state_;
    AcbreConfig config_;
    uint32_t sampleRate_;
    uint32_t maxFrames_;
    uint32_t channels_;
    AcbreSampleFormat sampleFormat_;
    AcbreDiagnostics diagnostics_;

    void fail(AcbreStatus status) noexcept;
};

} // namespace acbre

#endif // ACBRE_ENGINE_H
