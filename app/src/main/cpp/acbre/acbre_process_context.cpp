#include "acbre_process_context.h"

namespace acbre {

AcbreStatus validateProcessContext(const AcbreProcessContext& context) noexcept {
    if (context.channels != 2u) {
        return AcbreStatus::UNSUPPORTED_CHANNELS;
    }
    if (context.sampleFormat != AcbreSampleFormat::Float32) {
        return AcbreStatus::UNSUPPORTED_FORMAT;
    }
    if (context.bufferLayout != AcbreBufferLayout::Deinterleaved) {
        return AcbreStatus::UNSUPPORTED_FORMAT;
    }
    if (context.flags != ACBRE_PROCESS_FLAG_NONE) {
        return AcbreStatus::INVALID_ARGUMENT;
    }
    return AcbreStatus::OK;
}

} // namespace acbre
