#ifndef ACBRE_PROCESS_CONTEXT_H
#define ACBRE_PROCESS_CONTEXT_H

#include <cstdint>
#include "acbre_status.h"

namespace acbre {

enum class AcbreSampleFormat : uint32_t {
    Float32 = 0
};

// The native engine works on deinterleaved stereo buffers, matching the
// internal tmpBuffer[0] (left) and tmpBuffer[1] (right) layout of libjamesdsp.
// The interleaved JNI boundary is not converted inside this engine.
enum class AcbreBufferLayout : uint32_t {
    Deinterleaved = 0
};

constexpr uint32_t ACBRE_PROCESS_FLAG_NONE = 0u;

struct AcbreProcessContext {
    uint32_t sampleRate;
    uint32_t frames;
    uint32_t channels;
    AcbreSampleFormat sampleFormat;
    AcbreBufferLayout bufferLayout;
    uint32_t flags; // reserved, must be ACBRE_PROCESS_FLAG_NONE
};

AcbreStatus validateProcessContext(const AcbreProcessContext& context) noexcept;

} // namespace acbre

#endif // ACBRE_PROCESS_CONTEXT_H
