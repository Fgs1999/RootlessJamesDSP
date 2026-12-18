"""Harmonic Reconstruction Engine (HRE)."""
import numpy as np


class HarmonicReconstructionEngine:
    def __init__(self, fs, K_max=8, f_limit=None, p_decay=0.8, A_min=1e-3):
        self.fs = fs
        self.K_max = K_max
        self.f_limit = f_limit if f_limit is not None else min(0.45 * fs, 2000.0)
        self.p_decay = p_decay
        self.A_min = A_min
        self.phase_state = {}  # freq -> phase accumulator
        self.state = "INACTIVE"

    def _fft_partials(self, x, f0):
        N = len(x)
        w = np.hanning(N)
        X = np.fft.rfft(x * w)
        freqs = np.fft.rfftfreq(N, 1 / self.fs)
        # amplitud corregida por ventana (coherent gain ~0.5 para Hann)
        # usamos normalizacion: A = 2*|X|/sum(w)
        scale = 2.0 / np.sum(w)
        amps = np.abs(X) * scale
        phases = np.angle(X)
        partials = {}
        for k in range(1, self.K_max + 1):
            fk = k * f0
            if fk > self.f_limit:
                break
            idx = int(np.argmin(np.abs(freqs - fk)))
            if idx < len(freqs):
                partials[k] = {"freq": fk, "amp": float(amps[idx]), "phase": float(phases[idx])}
        return partials

    def process(self, x_block, f0, event_id=None):
        if f0 is None or f0 <= 0:
            self.state = "INACTIVE"
            return None
        self.state = "TRACKING"
        meas = self._fft_partials(x_block, f0)
        # amplitud fundamental medida (k=1)
        A0 = meas.get(1, {}).get("amp", 0.0)
        # generar parciales ausentes/debiles
        gen_partials = []
        for k in range(1, self.K_max + 1):
            fk = k * f0
            if fk > self.f_limit:
                break
            m = meas.get(k, {"amp": 0.0, "phase": 0.0})
            A_meas = m["amp"]
            if A_meas >= self.A_min:
                continue
            # amplitud objetivo
            # base de amplitud: primer parcial disponible (fundamental o primer armonico presente)
            base_amp = 0.1
            for kk in range(1, self.K_max+1):
                if meas.get(kk, {}).get("amp", 0) >= self.A_min:
                    base_amp = meas[kk]["amp"]
                    break
            if base_amp == 0.1 and meas.get(1, {}).get("amp",0) > 0:
                base_amp = meas[1]["amp"]
            A_target = base_amp * (k ** (-self.p_decay))
            A_gen = max(0.0, A_target - A_meas)
            if A_gen <= 0:
                continue
            # fase inicial
            phase0 = m["phase"]
            # actualizar acumulador de fase
            if fk not in self.phase_state:
                self.phase_state[fk] = phase0
            else:
                # alineacion suave
                self.phase_state[fk] = self.phase_state[fk] + 0.1 * (phase0 - self.phase_state[fk])
            gen_partials.append({"freq": fk, "amp": float(A_gen), "phase": float(self.phase_state[fk])})
        if not gen_partials:
            self.state = "TRACKING"
            return None
        self.state = "GENERATING"
        E_added = float(np.mean(np.array([p["amp"] for p in gen_partials]) ** 2)) * len(gen_partials)
        # energia aproximada del bloque generado
        N = len(x_block)
        v = np.zeros(N)
        t = np.arange(N) / self.fs
        for p in gen_partials:
            v += p["amp"] * np.sin(2 * np.pi * p["freq"] * t + p["phase"])
        E_added = float(np.mean(v ** 2))
        req = {
            "type": "GENERATE",
            "event_id": event_id,
            "component_id": "hre",
            "f0": float(f0),
            "partials": gen_partials,
            "amplitude": float(sum(p["amp"] for p in gen_partials)),
            "phase": 0.0,
            "priority": 2,
            "energy_budget": E_added,
            "stereo_mode": "CENTER",
            "payload": {},
            "state": "ACTIVE",
        }
        return req
