"""Stereo Integrity Engine (SIE)."""
import numpy as np


def metrics(l, r):
    l = np.asarray(l, float); r = np.asarray(r, float)
    E_l = float(np.mean(l ** 2) + 1e-12)
    E_r = float(np.mean(r ** 2) + 1e-12)
    corr = float(np.corrcoef(l, r)[0, 1]) if np.std(l) > 0 and np.std(r) > 0 else 0.0
    if np.isnan(corr):
        corr = 0.0
    mid = (l + r) / 2
    side = (l - r) / 2
    E_m = float(np.mean(mid ** 2))
    E_s = float(np.mean(side ** 2))
    ild = 10 * np.log10(E_l / E_r) if E_r > 0 else 0.0
    return {"corr": corr, "ild_db": float(ild), "E_mid": E_m, "E_side": E_s}


def decide_mode(m):
    if m["corr"] > 0.8 and abs(m["ild_db"]) < 2.0:
        return "CENTER"
    if m["corr"] < 0.5 or abs(m["ild_db"]) >= 2.0:
        return "PER_CHANNEL"
    # mezcla
    return "CENTER" if m["corr"] >= 0.65 else "PER_CHANNEL"


def place_contribution(v_mono, mode, l_ref, r_ref):
    """Devuelve (vL, vR) para una contribucion mono segun modo."""
    N = len(v_mono)
    if mode == "CENTER":
        vL = v_mono * 0.5
        vR = v_mono * 0.5
    elif mode == "PER_CHANNEL":
        # escalar por nivel relativo de canal
        sl = np.std(l_ref) + 1e-12
        sr = np.std(r_ref) + 1e-12
        tot = sl + sr
        vL = v_mono * (sl / tot)
        vR = v_mono * (sr / tot)
    else:
        vL = v_mono * 0.5
        vR = v_mono * 0.5
    return vL, vR
