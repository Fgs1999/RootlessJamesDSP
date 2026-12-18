#include "acbre_engine.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace acbre {

namespace {

constexpr uint32_t kMinSampleRate = 8000u;
constexpr uint32_t kMaxSampleRate = 384000u;
constexpr uint32_t kMaxPreparedFrames = 1048576u;

bool rangesOverlap(const float* a, size_t aCount,
                   const float* b, size_t bCount) noexcept {
    const uintptr_t aBegin = reinterpret_cast<uintptr_t>(a);
    const uintptr_t aEnd = aBegin + aCount * sizeof(float);
    const uintptr_t bBegin = reinterpret_cast<uintptr_t>(b);
    const uintptr_t bEnd = bBegin + bCount * sizeof(float);
    return aBegin < bEnd && bBegin < aEnd;
}

bool validInputOutputPair(const float* in, float* out, size_t frames) noexcept {
    if (in == out) {
        return true; // exact in-place, no copy needed
    }
    return !rangesOverlap(in, frames, out, frames);
}

} // namespace

AcbreEngine::AcbreEngine() noexcept
    : state_(AcbreState::Uninitialized),
      config_(defaultConfig()),
      sampleRate_(0u),
      maxFrames_(0u),
      channels_(0u),
      sampleFormat_(AcbreSampleFormat::Float32),
      diagnostics_{} {
    diagnostics_.state = state_;
    diagnostics_.lastStatus = AcbreStatus::OK;
}

void AcbreEngine::fail(AcbreStatus status) noexcept {
    diagnostics_.validationErrors++;
    diagnostics_.lastStatus = status;
    diagnostics_.state = state_;
}

AcbreStatus AcbreEngine::initialize() noexcept {
    if (state_ == AcbreState::Initialized || state_ == AcbreState::Prepared) {
        return AcbreStatus::OK;
    }
    state_ = AcbreState::Initialized;
    config_ = defaultConfig();
    sampleRate_ = 0u;
    maxFrames_ = 0u;
    channels_ = 0u;
    sampleFormat_ = AcbreSampleFormat::Float32;
    diagnostics_.preparedSampleRate = 0u;
    diagnostics_.preparedMaxFrames = 0u;
    diagnostics_.state = state_;
    diagnostics_.lastStatus = AcbreStatus::OK;
    return AcbreStatus::OK;
}

AcbreStatus AcbreEngine::prepare(const AcbrePrepareParams& params) noexcept {
    if (state_ != AcbreState::Initialized && state_ != AcbreState::Prepared) {
        fail(AcbreStatus::NOT_INITIALIZED);
        return AcbreStatus::NOT_INITIALIZED;
    }

    if (params.channels != 2u) {
        fail(AcbreStatus::UNSUPPORTED_CHANNELS);
        return AcbreStatus::UNSUPPORTED_CHANNELS;
    }
    if (params.sampleFormat != AcbreSampleFormat::Float32) {
        fail(AcbreStatus::UNSUPPORTED_FORMAT);
        return AcbreStatus::UNSUPPORTED_FORMAT;
    }
    if (params.sampleRate < kMinSampleRate || params.sampleRate > kMaxSampleRate) {
        fail(AcbreStatus::INVALID_ARGUMENT);
        return AcbreStatus::INVALID_ARGUMENT;
    }
    if (params.maxFrames == 0u || params.maxFrames > kMaxPreparedFrames) {
        fail(AcbreStatus::INVALID_ARGUMENT);
        return AcbreStatus::INVALID_ARGUMENT;
    }

    sampleRate_ = params.sampleRate;
    maxFrames_ = params.maxFrames;
    channels_ = params.channels;
    sampleFormat_ = params.sampleFormat;
    state_ = AcbreState::Prepared;
    diagnostics_.preparedSampleRate = sampleRate_;
    diagnostics_.preparedMaxFrames = maxFrames_;
    diagnostics_.state = state_;
    diagnostics_.lastStatus = AcbreStatus::OK;
    return AcbreStatus::OK;
}

AcbreStatus AcbreEngine::setConfig(const AcbreConfig& config) noexcept {
    if (state_ != AcbreState::Initialized && state_ != AcbreState::Prepared) {
        fail(AcbreStatus::NOT_INITIALIZED);
        return AcbreStatus::NOT_INITIALIZED;
    }
    const AcbreStatus validation = validateConfig(config);
    if (validation != AcbreStatus::OK) {
        fail(validation);
        return validation;
    }
    // All fields were validated first; the whole struct is replaced at once.
    config_ = config;
    diagnostics_.configUpdates++;
    diagnostics_.lastStatus = AcbreStatus::OK;
    diagnostics_.state = state_;
    return AcbreStatus::OK;
}

AcbreConfig AcbreEngine::config() const noexcept {
    return config_;
}

AcbreStatus AcbreEngine::process(const AcbreProcessContext& context,
                                 const float* inLeft,
                                 const float* inRight,
                                 float* outLeft,
                                 float* outRight) noexcept {
    if (state_ == AcbreState::Uninitialized) {
        fail(AcbreStatus::NOT_INITIALIZED);
        return AcbreStatus::NOT_INITIALIZED;
    }
    if (state_ == AcbreState::Error) {
        fail(AcbreStatus::INTERNAL_ERROR);
        return AcbreStatus::INTERNAL_ERROR;
    }
    if (state_ != AcbreState::Prepared) {
        fail(AcbreStatus::NOT_PREPARED);
        return AcbreStatus::NOT_PREPARED;
    }

    if (context.sampleRate != sampleRate_) {
        fail(AcbreStatus::INVALID_ARGUMENT);
        return AcbreStatus::INVALID_ARGUMENT;
    }
    const AcbreStatus contextStatus = validateProcessContext(context);
    if (contextStatus != AcbreStatus::OK) {
        fail(contextStatus);
        return contextStatus;
    }
    if (context.frames > maxFrames_) {
        fail(AcbreStatus::BUFFER_ERROR);
        return AcbreStatus::BUFFER_ERROR;
    }

    if (context.frames == 0u) {
        diagnostics_.processCalls++;
        diagnostics_.lastStatus = AcbreStatus::OK;
        diagnostics_.state = state_;
        return AcbreStatus::OK;
    }

    if (inLeft == nullptr || inRight == nullptr ||
        outLeft == nullptr || outRight == nullptr) {
        fail(AcbreStatus::BUFFER_ERROR);
        return AcbreStatus::BUFFER_ERROR;
    }

    const size_t frames = static_cast<size_t>(context.frames);
    if (outLeft != outRight && rangesOverlap(outLeft, frames, outRight, frames)) {
        fail(AcbreStatus::BUFFER_ERROR);
        return AcbreStatus::BUFFER_ERROR;
    }
    if (!validInputOutputPair(inLeft, outLeft, frames) ||
        !validInputOutputPair(inLeft, outRight, frames) ||
        !validInputOutputPair(inRight, outLeft, frames) ||
        !validInputOutputPair(inRight, outRight, frames)) {
        fail(AcbreStatus::BUFFER_ERROR);
        return AcbreStatus::BUFFER_ERROR;
    }

    // Exact bypass: y[n] = x[n]. memcpy preserves every bit, including NaN
    // payloads, infinities, subnormals and the sign of zero.
    if (inLeft != outLeft) {
        std::memcpy(outLeft, inLeft, frames * sizeof(float));
    }
    if (inRight != outRight) {
        std::memcpy(outRight, inRight, frames * sizeof(float));
    }

    diagnostics_.processCalls++;
    diagnostics_.framesProcessed += static_cast<uint64_t>(frames);
    diagnostics_.bypassedFrames += static_cast<uint64_t>(frames);
    diagnostics_.lastStatus = AcbreStatus::OK;
    diagnostics_.state = state_;
    return AcbreStatus::OK;
}

AcbreStatus AcbreEngine::reset() noexcept {
    if (state_ != AcbreState::Initialized && state_ != AcbreState::Prepared) {
        fail(AcbreStatus::NOT_INITIALIZED);
        return AcbreStatus::NOT_INITIALIZED;
    }
    // No DSP state exists in the skeleton. Configuration and prepared format
    // are kept; diagnostics are kept as observation data.
    diagnostics_.lastStatus = AcbreStatus::OK;
    diagnostics_.state = state_;
    return AcbreStatus::OK;
}

AcbreStatus AcbreEngine::release() noexcept {
    state_ = AcbreState::Uninitialized;
    config_ = defaultConfig();
    sampleRate_ = 0u;
    maxFrames_ = 0u;
    channels_ = 0u;
    sampleFormat_ = AcbreSampleFormat::Float32;
    diagnostics_.preparedSampleRate = 0u;
    diagnostics_.preparedMaxFrames = 0u;
    diagnostics_.state = state_;
    diagnostics_.lastStatus = AcbreStatus::OK;
    return AcbreStatus::OK;
}

AcbreState AcbreEngine::state() const noexcept {
    return state_;
}

AcbreDiagnostics AcbreEngine::diagnostics() const noexcept {
    AcbreDiagnostics copy = diagnostics_;
    copy.state = state_;
    return copy;
}

} // namespace acbre
