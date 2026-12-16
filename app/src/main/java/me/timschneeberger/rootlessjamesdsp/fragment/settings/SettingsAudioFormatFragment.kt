package me.timschneeberger.rootlessjamesdsp.fragment.settings

import android.content.Intent
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.AudioTrack
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import androidx.core.content.getSystemService
import androidx.preference.ListPreference
import androidx.preference.Preference
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import me.timschneeberger.rootlessjamesdsp.R
import me.timschneeberger.rootlessjamesdsp.interop.BenchmarkManager
import me.timschneeberger.rootlessjamesdsp.model.preference.AudioEncoding
import me.timschneeberger.rootlessjamesdsp.preference.MaterialSeekbarPreference
import me.timschneeberger.rootlessjamesdsp.preference.MaterialSwitchPreference
import me.timschneeberger.rootlessjamesdsp.utils.Constants
import me.timschneeberger.rootlessjamesdsp.utils.extensions.ContextExtensions.sendLocalBroadcast
import me.timschneeberger.rootlessjamesdsp.utils.extensions.ContextExtensions.toast
import me.timschneeberger.rootlessjamesdsp.utils.isRootless
import me.timschneeberger.rootlessjamesdsp.utils.preferences.Preferences
import org.koin.android.ext.android.inject
import kotlin.math.roundToInt

class SettingsAudioFormatFragment : SettingsBaseFragment() {

    private val encoding by lazy { findPreference<ListPreference>(getString(R.string.key_audioformat_encoding)) }
    private val bufferSize by lazy { findPreference<MaterialSeekbarPreference>(getString(R.string.key_audioformat_buffersize)) }
    private val benchmark by lazy { findPreference<MaterialSwitchPreference>(getString(R.string.key_audioformat_optimization_benchmark)) }
    private val benchmarkRefresh by lazy { findPreference<Preference>(getString(R.string.key_audioformat_optimization_refresh)) }

    private val preferences: Preferences.App by inject()

    override fun onCreatePreferences(savedInstanceState: Bundle?, rootKey: String?) {
        preferenceManager.sharedPreferencesName = Constants.PREF_APP
        setPreferencesFromResource(R.xml.app_audio_format_preferences, rootKey)

        // Plugin: hide audio format category
        encoding?.parent?.isVisible = isRootless()

        fun currentSampleRate(): Int {
            val audioManager = requireContext().getSystemService<AudioManager>()
            val rate = audioManager?.getProperty(AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE)?.toIntOrNull()
            return (rate?.takeIf { it > 0 } ?: 48000).coerceIn(44100, 48000)
        }

        fun encodingValue(): Int =
            encoding?.value?.toIntOrNull() ?: AudioEncoding.PcmFloat.value

        fun audioFormatOf(value: Int): Int =
            if (AudioEncoding.fromInt(value) == AudioEncoding.PcmShort) AudioFormat.ENCODING_PCM_16BIT
            else AudioFormat.ENCODING_PCM_FLOAT

        fun minimumBufferSamples(value: Int): Int {
            val rate = currentSampleRate()
            val format = audioFormatOf(value)
            val bytesPerSample = if (format == AudioFormat.ENCODING_PCM_16BIT) Short.SIZE_BYTES else Float.SIZE_BYTES
            val frameBytes = 2 * bytesPerSample
            val minBytes = maxOf(
                AudioRecord.getMinBufferSize(rate, AudioFormat.CHANNEL_IN_STEREO, format),
                AudioTrack.getMinBufferSize(rate, AudioFormat.CHANNEL_OUT_STEREO, format),
                0
            )
            val frames = (minBytes + frameBytes - 1) / frameBytes
            return frames * 2
        }

        fun currentBufferSamples(): Float {
            val value = bufferSize?.getValue() ?: 0f
            return if (value > 0f) value
            else preferences.getDefault<Float>(R.string.key_audioformat_buffersize)
        }

        fun updateEncodingSummary(value: String? = encoding?.value) {
            encoding?.summary = when (AudioEncoding.fromInt(value?.toIntOrNull() ?: AudioEncoding.PcmFloat.value)) {
                AudioEncoding.PcmShort -> getString(R.string.audio_format_encoding_summary_int16)
                AudioEncoding.PcmFloat -> getString(R.string.audio_format_encoding_summary_float)
            }
        }

        fun updateBufferSummary(value: Float? = currentBufferSamples()) {
            val rate = currentSampleRate()
            val samples = (value ?: 0f).toInt()
            val latencyMs = ((samples / 2) * 1000f / rate).roundToInt()
            bufferSize?.summary = getString(R.string.audio_format_buffer_size_summary, samples, latencyMs, rate)
        }

        fun requestHardReboot() {
            // Persist the new value before the service reads it.
            Handler(Looper.getMainLooper()).post {
                context?.sendLocalBroadcast(Intent(Constants.ACTION_SERVICE_HARD_REBOOT_CORE))
            }
        }

        fun runBenchmark() = context?.let { ctx ->
            BenchmarkManager.runBenchmarks(ctx) { success ->
                CoroutineScope(Dispatchers.Main).launch {
                    val cached = BenchmarkManager.hasBenchmarksCached()
                    benchmark?.isChecked = cached
                    if (!success) {
                        ctx.toast(R.string.audio_format_optimization_benchmark_failed, false)
                    }
                }
            }
        }

        updateEncodingSummary()
        updateBufferSummary()

        benchmark?.isChecked = BenchmarkManager.hasBenchmarksCached()
        benchmark?.setOnPreferenceChangeListener { _, newValue ->
            if (newValue as Boolean)
                runBenchmark()
            else
                BenchmarkManager.clearBenchmarks()
            true
        }
        benchmarkRefresh?.setOnPreferenceClickListener {
            runBenchmark()
            true
        }

        bufferSize?.setDefaultValue(preferences.getDefault<Float>(R.string.key_audioformat_buffersize))
        bufferSize?.setOnPreferenceChangeListener { _, newValue ->
            val samples = (newValue as Float).toInt()
            updateBufferSummary(newValue)
            val minimum = minimumBufferSamples(encodingValue())
            if (samples < minimum) {
                requireContext().toast(
                    getString(R.string.audio_format_buffer_size_warning_low_value, minimum),
                    false
                )
            } else if (samples <= 1024) {
                requireContext().toast(R.string.audio_format_buffer_size_warning_dropouts, false)
            }
            requestHardReboot()
            true
        }
        encoding?.setOnPreferenceChangeListener { _, newValue ->
            updateEncodingSummary(newValue as? String)
            updateBufferSummary()
            requestHardReboot()
            true
        }
    }

    companion object {
        fun newInstance(): SettingsAudioFormatFragment {
            return SettingsAudioFormatFragment()
        }
    }
}
