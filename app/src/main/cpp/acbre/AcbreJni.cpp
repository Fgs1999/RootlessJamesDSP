#include <jni.h>
#include <android/log.h>
#include <new>

#include "acbre_engine.h"
#include "acbre_config.h"
#include "acbre_process_context.h"
#include "acbre_status.h"

#define TAG "AcbreJni"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)
#define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, TAG, __VA_ARGS__)

using namespace acbre;

extern "C" {

static AcbreEngine* cast(jlong self) {
    if (self == 0L) return nullptr;
    return reinterpret_cast<AcbreEngine*>(self);
}

JNIEXPORT jlong JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_alloc(JNIEnv* env, jobject thiz) {
    (void)env; (void)thiz;
    AcbreEngine* e = new (std::nothrow) AcbreEngine();
    if (!e) {
        LOGE("alloc: failed to allocate AcbreEngine");
        return 0L;
    }
    e->initialize();
    return reinterpret_cast<jlong>(e);
}

JNIEXPORT void JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_free(JNIEnv* env, jobject thiz, jlong self) {
    (void)env; (void)thiz;
    AcbreEngine* e = cast(self);
    if (!e) return;
    e->shutdown();
    e->release();
    delete e;
}

JNIEXPORT jboolean JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_isHandleValid(JNIEnv* env, jobject thiz, jlong self) {
    (void)env; (void)thiz;
    return cast(self) != nullptr ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jint JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_initialize(JNIEnv* env, jobject thiz, jlong self) {
    (void)env; (void)thiz;
    AcbreEngine* e = cast(self);
    if (!e) return (jint)AcbreStatus::INVALID_ARGUMENT;
    return (jint)e->initialize();
}

JNIEXPORT jint JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_prepare(JNIEnv* env, jobject thiz, jlong self,
                                                                       jint sampleRate, jint maxFrames, jint channels, jint sampleFormat) {
    (void)env; (void)thiz;
    AcbreEngine* e = cast(self);
    if (!e) return (jint)AcbreStatus::INVALID_ARGUMENT;
    AcbrePrepareParams p{};
    p.sampleRate = (uint32_t)sampleRate;
    p.maxFrames = (uint32_t)maxFrames;
    p.channels = (uint32_t)channels;
    p.sampleFormat = (AcbreSampleFormat)sampleFormat;
    return (jint)e->prepare(p);
}

JNIEXPORT jint JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_setConfig(JNIEnv* env, jobject thiz, jlong self,
                                                                        jfloat amount, jfloat depth, jfloat punch, jfloat harmonics) {
    (void)env; (void)thiz;
    AcbreEngine* e = cast(self);
    if (!e) return (jint)AcbreStatus::INVALID_ARGUMENT;
    AcbreConfig c{};
    c.amount = amount;
    c.depth = depth;
    c.punch = punch;
    c.harmonics = harmonics;
    return (jint)e->setConfig(c);
}

JNIEXPORT jint JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_process(JNIEnv* env, jobject thiz, jlong self,
                                                                      jfloatArray inL, jfloatArray inR,
                                                                      jfloatArray outL, jfloatArray outR,
                                                                      jint frames, jint sampleRate, jint channels) {
    (void)thiz;
    AcbreEngine* e = cast(self);
    if (!e) return (jint)AcbreStatus::INVALID_ARGUMENT;
    if (frames < 0) return (jint)AcbreStatus::INVALID_ARGUMENT;
    if (inL == nullptr || inR == nullptr || outL == nullptr || outR == nullptr) {
        return (jint)AcbreStatus::BUFFER_ERROR;
    }
    jsize l1 = env->GetArrayLength(inL);
    jsize l2 = env->GetArrayLength(inR);
    jsize l3 = env->GetArrayLength(outL);
    jsize l4 = env->GetArrayLength(outR);
    if (l1 < frames || l2 < frames || l3 < frames || l4 < frames) {
        return (jint)AcbreStatus::BUFFER_ERROR;
    }

    float* pinL = env->GetFloatArrayElements(inL, nullptr);
    float* pinR = env->GetFloatArrayElements(inR, nullptr);
    float* poutL = env->GetFloatArrayElements(outL, nullptr);
    float* poutR = env->GetFloatArrayElements(outR, nullptr);
    if (!pinL || !pinR || !poutL || !poutR) {
        if (pinL) env->ReleaseFloatArrayElements(inL, pinL, JNI_ABORT);
        if (pinR) env->ReleaseFloatArrayElements(inR, pinR, JNI_ABORT);
        if (poutL) env->ReleaseFloatArrayElements(outL, poutL, JNI_ABORT);
        if (poutR) env->ReleaseFloatArrayElements(outR, poutR, JNI_ABORT);
        return (jint)AcbreStatus::INTERNAL_ERROR;
    }

    AcbreProcessContext ctx{};
    ctx.sampleRate = (uint32_t)sampleRate;
    ctx.frames = (uint32_t)frames;
    ctx.channels = (uint32_t)channels;
    ctx.sampleFormat = AcbreSampleFormat::Float32;
    ctx.bufferLayout = AcbreBufferLayout::Deinterleaved;
    ctx.flags = ACBRE_PROCESS_FLAG_NONE;

    AcbreStatus st = e->process(ctx, pinL, pinR, poutL, poutR);

    env->ReleaseFloatArrayElements(inL, pinL, JNI_ABORT);
    env->ReleaseFloatArrayElements(inR, pinR, JNI_ABORT);
    env->ReleaseFloatArrayElements(outL, poutL, 0);
    env->ReleaseFloatArrayElements(outR, poutR, 0);

    return (jint)st;
}

JNIEXPORT jint JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_reset(JNIEnv* env, jobject thiz, jlong self) {
    (void)env; (void)thiz;
    AcbreEngine* e = cast(self);
    if (!e) return (jint)AcbreStatus::INVALID_ARGUMENT;
    return (jint)e->reset();
}

JNIEXPORT jint JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_release(JNIEnv* env, jobject thiz, jlong self) {
    (void)env; (void)thiz;
    AcbreEngine* e = cast(self);
    if (!e) return (jint)AcbreStatus::INVALID_ARGUMENT;
    return (jint)e->release();
}

JNIEXPORT jint JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_state(JNIEnv* env, jobject thiz, jlong self) {
    (void)env; (void)thiz;
    AcbreEngine* e = cast(self);
    if (!e) return (jint)AcbreState::Error;
    return (jint)e->state();
}

JNIEXPORT jlongArray JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_getDiagnostics(JNIEnv* env, jobject thiz, jlong self) {
    (void)thiz;
    AcbreEngine* e = cast(self);
    if (!e) return nullptr;
    AcbreDiagnostics d = e->diagnostics();
    jlongArray arr = env->NewLongArray(13);
    if (!arr) return nullptr;
    jlong vals[13];
    vals[0] = (jlong)d.processCalls;
    vals[1] = (jlong)d.framesProcessed;
    vals[2] = (jlong)d.bypassedFrames;
    vals[3] = (jlong)d.validationErrors;
    vals[4] = (jlong)d.configUpdates;
    vals[5] = (jlong)d.activeFrames;
    vals[6] = (jlong)d.detectedEvents;
    vals[7] = (jlong)d.preparedSampleRate;
    vals[8] = (jlong)d.preparedMaxFrames;
    vals[9] = (jlong)d.lastF0MilliHz;
    vals[10] = (jlong)d.lastPeriodicityMilli;
    vals[11] = (jlong)d.state;
    vals[12] = (jlong)d.lastStatus;
    env->SetLongArrayRegion(arr, 0, 13, vals);
    return arr;
}

JNIEXPORT jstring JNICALL
Java_me_timschneeberger_rootlessjamesdsp_interop_AcbreWrapper_statusToString(JNIEnv* env, jobject thiz, jint status) {
    (void)thiz;
    return env->NewStringUTF(statusToString((AcbreStatus)status));
}

} // extern "C"
