"""Dynamic Bass Engine (DBE)."""
import numpy as np


def lowpass(x, fs, fc=120.0):
    # IIR 2nd order Butterworth-ish (simple) para simulacion
    from scipy.signal import butter, sosfilt
    sos = butter(2, fc / (fs / 2), btype='low', output='sos')
    return sosfilt(sos, x)


class DynamicBassEngine:
    def __init__(self, fs, tau_a=0.005, tau_r=0.05, tau_ref=5.0, g_max_db=6.0):
        self.fs = fs
        self.tau_a = tau_a
        self.tau_r = tau_r
        self.tau_ref = tau_ref
        self.g_max_db = g_max_db
        self.g = 1.0
        self.E_ref = None
        self.E_target = None
        self.state = "INACTIVE"

    def process(self, x_block, fs=None):
        if fs is not None and fs != self.fs:
            self.fs = fs
        x_lp = lowpass(x_block, self.fs)
        E_abs = float(np.mean(x_lp ** 2) + 1e-12)
        if self.E_ref is None:
            self.E_ref = E_abs
        # congelar ref durante transitorios no se maneja aqui; se asume bloque estable
        # actualizar ref lentamente
        alpha_r = 1 - np.exp(-len(x_block) / (self.fs * self.tau_ref))
        self.E_ref = (1 - alpha_r) * self.E_ref + alpha_r * E_abs
        E_floor = 1e-4
        k = 1.0
        self.E_target = max(E_floor, k * self.E_ref)
        # histéresis simple
        if abs(E_abs / (self.E_ref + 1e-12) - 1.0) < 0.1:
            pass
        if E_abs < 1e-5:
            g_target = 1.0
            self.state = "INACTIVE"
        else:
            g_raw = np.sqrt(self.E_target / (E_abs + 1e-12))
            g_db = 20 * np.log10(max(g_raw, 1e-12))
            g_db = float(np.clip(g_db, 0.0, self.g_max_db))
            g_target = 10 ** (g_db / 20.0)
            self.state = "ACTIVE"
        # attack/release
        if g_target > self.g:
            alpha = 1 - np.exp(-len(x_block) / (self.fs * self.tau_a))
        else:
            alpha = 1 - np.exp(-len(x_block) / (self.fs * self.tau_r))
        self.g = self.g + alpha * (g_target - self.g)
        # energia añadida
        v = (self.g - 1.0) * x_lp
        E_added = float(np.mean(v ** 2))
        req = {
            "type": "REINFORCE",
            "event_id": None,
            "component_id": "dbe",
            "f0": None,
            "partials": 0,
            "amplitude": float(self.g - 1.0),
            "phase": 0.0,
            "priority": 4,  # mayor = más prioridad
            "energy_budget": E_added,
            "stereo_mode": "PER_CHANNEL",
            "payload": {"signal": x_lp.copy(), "gain": float(self.g - 1.0)},
            "state": "ACTIVE" if self.state == "ACTIVE" else "PENDING",
        }
        return req, v
