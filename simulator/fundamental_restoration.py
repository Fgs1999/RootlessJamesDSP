"""Fundamental Restoration Engine (FRE)."""
import numpy as np


class FundamentalRestorationEngine:
    def __init__(self, fs, theta_weak=0.3, theta_suff=0.8):
        self.fs = fs
        self.theta_weak = theta_weak
        self.theta_suff = theta_suff
        self.state = "IDLE"

    def _measure(self, x_block, f0):
        N = len(x_block)
        w = np.hanning(N)
        X = np.fft.rfft(x_block * w)
        freqs = np.fft.rfftfreq(N, 1 / self.fs)
        scale = 2.0 / np.sum(w)
        amps = np.abs(X) * scale
        # fundamental
        idx0 = int(np.argmin(np.abs(freqs - f0)))
        A0 = float(amps[idx0]) if idx0 < len(amps) else 0.0
        # first harmonic
        idx1 = int(np.argmin(np.abs(freqs - 2 * f0)))
        A1 = float(amps[idx1]) if idx1 < len(amps) else 0.0
        return A0, A1

    def process(self, x_block, f0, periodicity=0.0, event_id=None):
        if f0 is None or f0 <= 0:
            self.state = "IDLE"
            return None
        if periodicity < 0.7:
            self.state = "IDLE"
            return None  # non-periodic
        A0, A1 = self._measure(x_block, f0)
        # caso 4: suficiente
        if A1 > 0 and A0 >= self.theta_suff * A1:
            self.state = "IDLE"
            return None
        # caso 5: no periodico ya manejado
        # caso 3: ambigua (periodicidad media) -> no generar
        if periodicity < 0.8:
            self.state = "IDLE"
            return None
        # caso 1: debil
        if A0 > 0 and A1 > 0 and A0 < self.theta_weak * A1:
            amp_gen = (self.theta_weak * A1 - A0) * 0.5
            self.state = "REINFORCING"
        # caso 2: ausente
        elif A0 <= 1e-6 and A1 > 0:
            amp_gen = 0.5 * A1
            self.state = "GENERATING"
        else:
            self.state = "IDLE"
            return None
        if amp_gen <= 0:
            return None
        N = len(x_block)
        t = np.arange(N) / self.fs
        v = amp_gen * np.sin(2 * np.pi * f0 * t)
        E_added = float(np.mean(v ** 2))
        req = {
            "type": "GENERATE",
            "event_id": event_id,
            "component_id": "fre",
            "f0": float(f0),
            "partials": [{"freq": float(f0), "amp": float(amp_gen), "phase": 0.0}],
            "amplitude": float(amp_gen),
            "phase": 0.0,
            "priority": 3,
            "energy_budget": E_added,
            "stereo_mode": "CENTER",
            "payload": {},
            "state": "ACTIVE",
        }
        return req
