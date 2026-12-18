package me.timschneeberger.rootlessjamesdsp.interop

typealias AcbreHandle = Long

object AcbreWrapper {
    // Memory management
    external fun alloc(): AcbreHandle
    external fun free(self: AcbreHandle)
    external fun isHandleValid(self: AcbreHandle): Boolean

    // Lifecycle
    external fun initialize(self: AcbreHandle): Int
    external fun prepare(self: AcbreHandle, sampleRate: Int, maxFrames: Int, channels: Int, sampleFormat: Int): Int
    external fun reset(self: AcbreHandle): Int
    external fun release(self: AcbreHandle): Int

    // Config (amount, depth, punch, harmonics in [0,1])
    external fun setConfig(self: AcbreHandle, amount: Float, depth: Float, punch: Float, harmonics: Float): Int

    // Processing on deinterleaved stereo float buffers
    external fun process(self: AcbreHandle,
                        inL: FloatArray, inR: FloatArray,
                        outL: FloatArray, outR: FloatArray,
                        frames: Int, sampleRate: Int, channels: Int): Int

    // State
    external fun state(self: AcbreHandle): Int

    // Diagnostics: long[13] in order:
    // processCalls, framesProcessed, bypassedFrames, validationErrors, configUpdates,
    // activeFrames, detectedEvents, preparedSampleRate, preparedMaxFrames, lastF0MilliHz,
    // lastPeriodicityMilli, state, lastStatus
    external fun getDiagnostics(self: AcbreHandle): LongArray?

    external fun statusToString(status: Int): String

    init {
        System.loadLibrary("acbre")
    }
}
