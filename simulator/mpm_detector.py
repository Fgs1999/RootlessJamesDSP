"""Detector NSDF/MPM."""
import numpy as np


def nsdf(x, tau):
    x = np.asarray(x, dtype=float)
    W = len(x)
    if tau >= W:
        return 0.0
    num = 2.0 * np.sum(x[:W - tau] * x[tau:])
    den = np.sum(x[:W - tau] ** 2) + np.sum(x[tau:] ** 2)
    if den <= 0:
        return 0.0
    return float(num / den)


def mpm(x, fs, f_min=20.0, f_max=250.0, eta=0.9):
    x = np.asarray(x, dtype=float)
    W = len(x)
    tau_min = int(np.floor(fs / f_max))
    tau_max = int(np.ceil(fs / f_min))
    tau_max = min(tau_max, W - 1)
    if tau_max <= tau_min:
        return None, 0.0
    vals = np.array([nsdf(x, t) for t in range(tau_min, tau_max + 1)])
    # MPM: mayor pico; correccion de octava: si un submultiplo tiene pico comparable, preferir mayor tau
    # Encontrar picos locales
    peaks = []
    for i in range(1, len(vals) - 1):
        if vals[i] > vals[i - 1] and vals[i] >= vals[i + 1]:
            peaks.append((i + tau_min, vals[i]))
    if not peaks:
        idx = int(np.argmax(vals))
        tau_star = idx + tau_min
        peak_val = vals[idx]
    else:
        maxv = max(p[1] for p in peaks)
        thresh = eta * maxv
        cand = [p for p in peaks if p[1] >= thresh]
        if not cand:
            cand = [max(peaks, key=lambda p: p[1])]
        # elegir el primer pico por encima del umbral escaneando de tau_min hacia arriba
        # (periodo mas corto = frecuencia fundamental), evitando octavas submultiples
        tau_star, peak_val = min(cand, key=lambda p: p[0])
    # interpolacion parabolica
    if tau_min < tau_star < tau_max:
        a = nsdf(x, tau_star - 1)
        b = nsdf(x, tau_star)
        c = nsdf(x, tau_star + 1)
        denom = (a - 2 * b + c)
        if denom != 0:
            shift = (a - c) / (2 * denom)
            tau_est = tau_star + shift
        else:
            tau_est = tau_star
    else:
        tau_est = tau_star
    if tau_est <= 0:
        return None, 0.0
    f0 = fs / tau_est
    periodicity = float(peak_val)
    return float(f0), periodicity
