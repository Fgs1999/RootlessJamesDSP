"""Detector YIN."""
import numpy as np


def yin(x, fs, f_min=20.0, f_max=250.0, beta=0.15):
    """Devuelve f0 estimada (Hz) o None si no hay periodicidad."""
    x = np.asarray(x, dtype=float)
    W = len(x)
    tau_min = int(np.floor(fs / f_max))
    tau_max = int(np.ceil(fs / f_min))
    tau_max = min(tau_max, W // 2)
    if tau_max <= tau_min:
        return None, 0.0
    # diferencia
    d = np.zeros(tau_max + 1)
    for tau in range(1, tau_max + 1):
        diff = x[:W - tau] - x[tau:]
        d[tau] = np.sum(diff * diff)
    # CMND
    cmnd = np.ones(tau_max + 1)
    running = 0.0
    for tau in range(1, tau_max + 1):
        running += d[tau]
        if running > 0:
            cmnd[tau] = d[tau] * tau / running
        else:
            cmnd[tau] = 1.0
    # buscar primer tau con cmnd < beta y minimo local
    tau_star = None
    for tau in range(tau_min, tau_max):
        if cmnd[tau] < beta and cmnd[tau] < cmnd[tau + 1] and (tau == tau_min or cmnd[tau] <= cmnd[tau - 1]):
            tau_star = tau
            break
    if tau_star is None:
        # tomar minimo global
        tau_star = int(np.argmin(cmnd[tau_min:tau_max + 1])) + tau_min
    if tau_star < 1:
        return None, 0.0
    # interpolacion parabolica
    if 1 <= tau_star < tau_max:
        a = cmnd[tau_star - 1]
        b = cmnd[tau_star]
        c = cmnd[tau_star + 1]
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
    periodicity = 1.0 - np.min(cmnd[tau_min:tau_max + 1])
    return float(f0), float(periodicity)
