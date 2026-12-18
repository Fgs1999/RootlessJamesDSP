"""Metricas para validacion ACBRE."""
import numpy as np


def freq_error(est, true):
    return float(est - true), float((est - true) / true) if true != 0 else float('inf')


def rms(x):
    return float(np.sqrt(np.mean(np.asarray(x, float) ** 2)))


def energy(x):
    return float(np.mean(np.asarray(x, float) ** 2))


def thd(x, fs, f0):
    # THD simple: energia de armonicos / fundamental
    N = len(x)
    w = np.hanning(N)
    X = np.fft.rfft(x * w)
    freqs = np.fft.rfftfreq(N, 1 / fs)
    # fundamental bin
    idx0 = int(np.argmin(np.abs(freqs - f0)))
    E0 = abs(X[idx0]) ** 2
    Eh = 0.0
    for k in range(2, 8):
        idx = int(np.argmin(np.abs(freqs - k * f0)))
        if idx < len(X):
            Eh += abs(X[idx]) ** 2
    return float(np.sqrt(Eh / (E0 + 1e-12)))


def aliasing_metric(x, fs, f0, n_harm=8):
    # energia por encima de f_limit / total
    N = len(x)
    X = np.abs(np.fft.rfft(x))
    freqs = np.fft.rfftfreq(N, 1 / fs)
    total = np.sum(X ** 2) + 1e-12
    high = np.sum(X[freqs > 0.45 * fs] ** 2)
    return float(high / total)


def continuity(x):
    d = np.diff(x)
    return float(np.max(np.abs(d))) if len(d) else 0.0


def cpu_estimate(n_ops):
    return float(n_ops)
