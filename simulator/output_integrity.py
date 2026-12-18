"""Output Integrity Manager (OIM)."""
import numpy as np
from scipy.signal import butter, sosfilt


def dc_remove(v, fs, fc=5.0):
    sos = butter(1, fc / (fs / 2), btype='high', output='sos')
    return sosfilt(sos, v)


def true_peak(x, fs):
    # sobremuestreo 2x simple (zero stuffing + filtro)
    from scipy.signal import resample_poly
    up = resample_poly(x, 2, 1)
    return float(np.max(np.abs(up)))


def apply(x_block, v_block, fs, headroom_db=-3.0):
    x = np.asarray(x_block, float)
    v = np.asarray(v_block, float)
    H = 10 ** (headroom_db / 20.0)
    # DC removal on contribution only
    v = dc_remove(v, fs)
    # headroom protection on x+v
    y = x + v
    peak = np.max(np.abs(y)) if len(y) else 0.0
    scale = 1.0
    if peak > H and peak > 0:
        scale = H / peak
        v = v * scale
        y = x + v
    tp = true_peak(y, fs)
    metrics = {
        "peak": float(np.max(np.abs(y))) if len(y) else 0.0,
        "true_peak": float(tp),
        "headroom": float(H),
        "scale": float(scale),
        "dc": float(np.mean(y)),
    }
    return y, v, metrics
