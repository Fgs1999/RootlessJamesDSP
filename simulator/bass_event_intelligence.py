"""Bass Event Intelligence (BEI) para ACBRE v2.0."""
import numpy as np
from yin_detector import yin
from mpm_detector import mpm


BANDS = {
    "A": (20.0, 60.0, 8192, 2048),
    "B": (60.0, 120.0, 4096, 1024),
    "C": (120.0, 250.0, 2048, 512),
}


def band_for_f0(f0):
    if f0 < 60:
        return "A"
    if f0 < 120:
        return "B"
    return "C"


class BassEventIntelligence:
    def __init__(self, fs, history_len=16384):
        self.fs = fs
        self.history = np.zeros(history_len)
        self.pos = 0
        self.filled = 0
        self.f0_prev = None
        self.periodicity_prev = 0.0
        self.classification = "UNKNOWN"
        self.transient = False
        self.energy_prev = 0.0
        self.event_id_counter = 0
        self.current_event_id = None

    def push(self, block):
        block = np.asarray(block, dtype=float)
        n = len(block)
        if n <= len(self.history):
            idx = self.pos
            end = idx + n
            if end <= len(self.history):
                self.history[idx:end] = block
            else:
                part = len(self.history) - idx
                self.history[idx:] = block[:part]
                self.history[:end - len(self.history)] = block[part:]
            self.pos = (self.pos + n) % len(self.history)
            self.filled = min(self.filled + n, len(self.history))

    def _window(self, N):
        # devolver ultimas N muestras en orden
        if self.filled < N:
            return None
        start = (self.pos - N) % len(self.history)
        if start + N <= len(self.history):
            return self.history[start:start + N].copy()
        part = len(self.history) - start
        return np.concatenate([self.history[start:], self.history[:N - part]])

    def analyze(self, block_energy=None):
        # energia del bloque actual
        if block_energy is None:
            w = self._window(512)
            if w is None:
                return None
            energy = float(np.mean(w ** 2))
        else:
            energy = float(block_energy)
        # transitorio
        dE = energy - self.energy_prev
        transient = dE > 0.01 and energy > 1e-5
        self.transient = transient
        self.energy_prev = energy

        # elegir banda por energia / probar todas
        results = {}
        for name, (f_lo, f_hi, N, hop) in BANDS.items():
            w = self._window(N)
            if w is None:
                continue
            f_y, p_y = yin(w, self.fs, f_min=f_lo, f_max=f_hi)
            f_m, p_m = mpm(w, self.fs, f_min=f_lo, f_max=f_hi)
            results[name] = {"yin": (f_y, p_y), "mpm": (f_m, p_m)}

        # seleccionar mejor: mayor periodicidad
        best = None
        for name, r in results.items():
            for est, (f, p) in [("yin", r["yin"]), ("mpm", r["mpm"])]:
                if f is None:
                    continue
                if best is None or p > best[2]:
                    best = (name, est, p, f)
        if best is None:
            self.classification = "UNKNOWN"
            return None

        name, est, p, f = best
        if p < 0.7:
            self.classification = "UNKNOWN"
            return None
        # seguimiento
        if self.f0_prev is not None and p < 0.7 * self.periodicity_prev:
            # mantener anterior si nueva medicion debil
            f = self.f0_prev
            p = self.periodicity_prev
        if self.f0_prev is not None:
            if abs(f - self.f0_prev) / self.f0_prev > 0.05 and p <= self.periodicity_prev + 0.1:
                f = self.f0_prev
        # clasificacion
        if transient and energy > 1e-4:
            cls = "KICK"
        elif p >= 0.7 and self.f0_prev is not None and abs(f - self.f0_prev) / max(self.f0_prev, 1e-9) < 0.05:
            cls = "SUSTAINED"
        elif p >= 0.7:
            cls = "SUSTAINED"
        else:
            cls = "UNKNOWN"
        self.f0_prev = f
        self.periodicity_prev = p
        self.classification = cls
        if self.current_event_id is None:
            self.event_id_counter += 1
            self.current_event_id = self.event_id_counter
        return {
            "event_id": self.current_event_id,
            "f0": float(f),
            "periodicity": float(p),
            "band": name,
            "estimator": est,
            "classification": cls,
            "transient": transient,
        }
