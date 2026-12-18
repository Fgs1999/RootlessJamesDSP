#ifndef ACBRE_STATUS_H
#define ACBRE_STATUS_H

#include <cstdint>

namespace acbre {

enum class AcbreStatus : int32_t {
    OK = 0,
    NOT_INITIALIZED = 1,
    NOT_PREPARED = 2,
    INVALID_ARGUMENT = 3,
    UNSUPPORTED_FORMAT = 4,
    UNSUPPORTED_CHANNELS = 5,
    BUFFER_ERROR = 6,
    INTERNAL_ERROR = 7
};

inline const char* statusToString(AcbreStatus status) noexcept {
    switch (status) {
        case AcbreStatus::OK: return "OK";
        case AcbreStatus::NOT_INITIALIZED: return "NOT_INITIALIZED";
        case AcbreStatus::NOT_PREPARED: return "NOT_PREPARED";
        case AcbreStatus::INVALID_ARGUMENT: return "INVALID_ARGUMENT";
        case AcbreStatus::UNSUPPORTED_FORMAT: return "UNSUPPORTED_FORMAT";
        case AcbreStatus::UNSUPPORTED_CHANNELS: return "UNSUPPORTED_CHANNELS";
        case AcbreStatus::BUFFER_ERROR: return "BUFFER_ERROR";
        case AcbreStatus::INTERNAL_ERROR: return "INTERNAL_ERROR";
    }
    return "UNKNOWN";
}

} // namespace acbre

#endif // ACBRE_STATUS_H
