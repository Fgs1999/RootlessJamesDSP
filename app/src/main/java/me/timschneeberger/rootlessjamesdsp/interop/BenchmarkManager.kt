package me.timschneeberger.rootlessjamesdsp.interop

import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import me.timschneeberger.rootlessjamesdsp.R
import me.timschneeberger.rootlessjamesdsp.utils.preferences.Preferences
import me.timschneeberger.rootlessjamesdsp.view.ProgressDialog
import org.koin.core.component.KoinComponent
import org.koin.core.component.inject
import timber.log.Timber

object BenchmarkManager : KoinComponent {
    private val varPrefs by inject<Preferences.Var>()

    @Volatile
    private var activeJob: Job? = null

    @Volatile
    private var nativeBenchmarkRunning = false

    private fun deviceMeta(): String = listOf(
        Build.FINGERPRINT,
        Build.VERSION.SDK_INT.toString(),
        Runtime.getRuntime().availableProcessors().toString()
    ).joinToString(";")

    private fun parseArray(raw: String): DoubleArray? {
        val parts = raw.split(';')
        if (parts.size != JamesDspWrapper.getBenchmarkSize())
            return null
        val values = DoubleArray(parts.size)
        for (i in parts.indices) {
            values[i] = parts[i].toDoubleOrNull() ?: return null
        }
        return values
    }

    private fun isValid(c0: DoubleArray, c1: DoubleArray): Boolean {
        if (c0.size != c1.size || c0.isEmpty())
            return false
        return c0.all { it.isFinite() && it >= 0.0 } && c1.all { it.isFinite() && it > 0.0 }
    }

    private fun readCached(): Pair<DoubleArray, DoubleArray>? {
        val c0 = parseArray(varPrefs.get<String>(R.string.key_benchmark_c0)) ?: return null
        val c1 = parseArray(varPrefs.get<String>(R.string.key_benchmark_c1)) ?: return null
        if (!isValid(c0, c1)) {
            Timber.w("Cached benchmarks are invalid")
            return null
        }
        return c0 to c1
    }

    fun hasBenchmarksCached(): Boolean {
        if (varPrefs.get(R.string.key_benchmark_meta, "", String::class) != deviceMeta())
            return false
        return readCached() != null
    }

    fun loadBenchmarksFromCache() {
        if (!hasBenchmarksCached()) {
            Timber.d("No valid benchmark cache for this device")
            return
        }
        val cached = readCached() ?: return
        Timber.d("Loading benchmarks from cache")
        JamesDspWrapper.loadBenchmark(cached.first, cached.second)
    }

    fun runBenchmarks(context: Context, onFinished: (success: Boolean) -> Unit) {
        if (activeJob?.isActive == true || nativeBenchmarkRunning) {
            Timber.w("Benchmark already running")
            onFinished(false)
            return
        }

        val mainHandler = Handler(Looper.getMainLooper())
        var finished = false
        lateinit var dialog: ProgressDialog

        fun complete(success: Boolean) {
            if (finished)
                return
            finished = true
            mainHandler.post {
                try {
                    dialog.dismiss()
                } catch (_: Exception) {
                }
                onFinished(success)
            }
        }

        dialog = ProgressDialog(context) {
            activeJob?.cancel()
        }.apply {
            isIndeterminate = true
            title = context.getString(R.string.preparing)
        }

        val job = CoroutineScope(Dispatchers.Default).launch {
            try {
                mainHandler.post {
                    try {
                        dialog.title = context.getString(R.string.audio_format_optimization_benchmark_ongoing)
                    } catch (_: Exception) {
                    }
                }

                val size = JamesDspWrapper.getBenchmarkSize()
                val c0 = DoubleArray(size)
                val c1 = DoubleArray(size)

                nativeBenchmarkRunning = true
                try {
                    JamesDspWrapper.runBenchmark(c0, c1)
                } finally {
                    nativeBenchmarkRunning = false
                }
                ensureActive()

                if (!isValid(c0, c1)) {
                    Timber.e("Benchmark produced invalid data")
                    if (!hasBenchmarksCached())
                        JamesDspWrapper.resetBenchmark()
                    complete(false)
                    return@launch
                }

                varPrefs.set(R.string.key_benchmark_c0, c0.joinToString(";"))
                varPrefs.set(R.string.key_benchmark_c1, c1.joinToString(";"))
                varPrefs.set(R.string.key_benchmark_meta, deviceMeta())

                Timber.d("benchmark c0: " + c0.joinToString(";"))
                Timber.d("benchmark c1: " + c1.joinToString(";"))

                complete(true)
            } catch (ex: CancellationException) {
                Timber.d("Benchmark cancelled")
                if (!hasBenchmarksCached())
                    JamesDspWrapper.resetBenchmark()
                complete(false)
            } catch (ex: Exception) {
                Timber.e(ex, "Benchmark failed")
                if (!hasBenchmarksCached())
                    JamesDspWrapper.resetBenchmark()
                complete(false)
            }
        }

        activeJob = job
        job.invokeOnCompletion { activeJob = null }
    }

    fun clearBenchmarks() {
        varPrefs.set(R.string.key_benchmark_c0, "")
        varPrefs.set(R.string.key_benchmark_c1, "")
        varPrefs.set(R.string.key_benchmark_meta, "")
        JamesDspWrapper.resetBenchmark()
    }
}
