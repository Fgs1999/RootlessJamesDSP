"""Generador de señales de prueba para ACBRE v2.0.

Todas las señales son reproducibles: se fija la semilla cuando hay aleatoriedad.
"""
import numpy as np


def sine(freq, fs, dur, amp=1.0, phase=0.0):
    t = np.arange(int(dur * fs)) / fs
    return amp * np.sin(2 * np.pi * freq * t + phase)


def harmonics(f0, fs, dur, amps=None, phases=None):
    """Señal con fundamental y armónicos. amps: lista de amplitudes por parcial (k=1..)."""
    if amps is None:
        amps = [1.0] + [0.5 / k for k in range(2, 6)]
    if phases is None:
        phases = [0.0] * len(amps)
    t = np.arange(int(dur * fs)) / fs
    x = np.zeros_like(t)
    for i, a in enumerate(amps):
        k = i + 1
        x += a * np.sin(2 * np.pi * (k * f0) * t + phases[i])
    return x


def weak_fundamental(f0, fs, dur, ratio=0.1):
    """Fundamental presente pero débil frente al primer armónico."""
    amps = [ratio, 1.0, 0.5, 0.25]
    return harmonics(f0, fs, dur, amps=amps)


def missing_fundamental(f0, fs, dur):
    """Fundamental ausente, armónicos presentes."""
    amps = [0.0, 1.0, 0.7, 0.5, 0.3]
    return harmonics(f0, fs, dur, amps=amps)


def electric_bass(f0, fs, dur, seed=0):
    rng = np.random.default_rng(seed)
    # fundamental + armónicos con decaimiento + leve ruido
    amps = [1.0, 0.6, 0.35, 0.2, 0.1]
    x = harmonics(f0, fs, dur, amps=amps)
    # envolvente de decaimiento exponencial por nota
    t = np.arange(len(x)) / fs
    env = np.exp(-t * 1.5)
    x = x * env
    x += 0.001 * rng.standard_normal(len(x))
    return x


def kick(fs, dur=0.3, f0=60.0):
    t = np.arange(int(dur * fs)) / fs
    # transitorio broadband + decaimiento
    env = np.exp(-t * 30)
    x = env * np.sin(2 * np.pi * f0 * t)
    # ruido broadband
    rng = np.random.default_rng(1)
    x += 0.3 * env * rng.standard_normal(len(t))
    return x


def sustained_bass(f0, fs, dur):
    return harmonics(f0, fs, dur, amps=[1.0, 0.4, 0.2])


def bass_plus_kick(f0, fs, dur, seed=0):
    x = sustained_bass(f0, fs, dur)
    k = kick(fs, dur=0.1)
    # superponer kick al inicio
    x[:len(k)] += k * 0.8
    return x


def two_fundamentals(f1, f2, fs, dur):
    x1 = harmonics(f1, fs, dur, amps=[1.0, 0.4])
    x2 = harmonics(f2, fs, dur, amps=[0.8, 0.3])
    return x1 + x2


def sweep(f_start, f_end, fs, dur):
    t = np.arange(int(dur * fs)) / fs
    phase = 2 * np.pi * (f_start * t + (f_end - f_start) * t**2 / (2 * dur))
    return np.sin(phase)


def freq_step(f1, f2, fs, dur, split=0.5):
    n = int(dur * fs)
    n1 = int(split * n)
    x = np.zeros(n)
    x[:n1] = sine(f1, fs, split * dur)
    x[n1:] = sine(f2, fs, (1 - split) * dur)
    return x


def stereo_signal(mono, corr=1.0, ild_db=0.0, seed=0):
    """Convierte mono en estéreo con correlación e ILD controlados."""
    rng = np.random.default_rng(seed)
    n = len(mono)
    # canal derecho = corr*mono escalado + ruido independiente
    scale_r = 10 ** (ild_db / 20.0)
    noise = rng.standard_normal(n) * 0.01
    r = corr * mono * scale_r + np.sqrt(max(0, 1 - corr**2)) * noise * np.std(mono)
    l = mono.copy()
    return l, r * (np.std(mono) / (np.std(r) + 1e-12)) if np.std(r) > 0 else r


def noise(fs, dur, level=0.01, seed=0):
    rng = np.random.default_rng(seed)
    return level * rng.standard_normal(int(dur * fs))


def silence(dur, fs):
    return np.zeros(int(dur * fs))


def clipping(x, threshold=0.9):
    return np.clip(x, -threshold, threshold)


def intersample_peaks(x, fs):
    # insertar un pico intersample elevando una muestra
    y = x.copy()
    if len(y) > 10:
        y[10] = 1.2 * np.max(np.abs(x))
    return y
