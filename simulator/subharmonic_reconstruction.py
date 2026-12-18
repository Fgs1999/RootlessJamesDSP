"""Subharmonic Reconstruction Engine (SRE)."""
import numpy as np


class SubharmonicReconstructionEngine:
    def __init__(self, fs, enable_second=False):
        self.fs = fs
        self.enable_second = enable_second
        self.phase_state = None
        self._last_event = None
        self.state = "INACTIVE"
        self.active_frames = 0

    def _anchor_phase(self, x_lp, f0):
        T0 = self.fs / f0
        # fase fundamental en el bloque
        t = np.arange(len(x_lp)) / self.fs
        sinr = np.sum(x_lp * np.sin(2 * np.pi * f0 * t))
        cosr = np.sum(x_lp * np.cos(2 * np.pi * f0 * t))
        phi0 = np.arctan2(sinr, cosr)
        # dos opciones
        opts = [phi0 / 2.0, phi0 / 2.0 + np.pi]
        best = opts[0]
        best_corr = -1e9
        for ph in opts:
            sub = np.sin(2 * np.pi * (f0 / 2) * t + ph)
            corr = np.corrcoef(sub, x_lp)[0, 1]
            if np.isnan(corr):
                corr = 0.0
            if corr > best_corr:
                best_corr = corr
                best = ph
        return best

    def process(self, x_block, f0, event, periodicity=0.0, event_classification="UNKNOWN"):
        if self._last_event is None or self._last_event != event:
            self.active_frames = 0
            self.phase_state = None
            self._last_event = event
        if f0 is None or f0 <= 0:
            self.state = "INACTIVE"
            return None
        # condiciones de activacion
        if event_classification != "SUSTAINED":
            self.state = "INACTIVE"
            return None
        if periodicity < 0.7:
            self.state = "INACTIVE"
            return None
        self.active_frames += 1
        if self.active_frames < 5:
            self.state = "ARMED"
            return None
        self.state = "ACTIVE"
        from dynamic_bass_engine import lowpass
        x_lp = lowpass(x_block, self.fs)
        env = float(np.sqrt(np.mean(x_lp ** 2) + 1e-12))
        # amplitud
        A_sub = 0.5 * env
        # fase anclada
        if self.phase_state is None:
            self.phase_state = self._anchor_phase(x_lp, f0)
        else:
            # continuidad: avanzar fase
            self.phase_state = self.phase_state + np.pi * len(x_block) / self.fs * f0  # incremento sub
            # suavizar hacia anclaje del bloque
            anchor = self._anchor_phase(x_lp, f0)
            self.phase_state = self.phase_state + 0.1 * (anchor - self.phase_state)
        # sintesis
        N = len(x_block)
        t = np.arange(N) / self.fs
        v = A_sub * np.sin(2 * np.pi * (f0 / 2) * t + self.phase_state)
        E_added = float(np.mean(v ** 2))
        partials = [{"freq": f0 / 2, "amp": float(A_sub), "phase": float(self.phase_state)}]
        if self.enable_second:
            v2 = (A_sub * 0.3) * np.sin(2 * np.pi * (f0 / 4) * t + self.phase_state / 2)
            v += v2
            E_added = float(np.mean(v ** 2))
            partials.append({"freq": f0 / 4, "amp": float(A_sub * 0.3), "phase": float(self.phase_state / 2)})
        req = {
            "type": "GENERATE",
            "event_id": event,
            "component_id": "sre",
            "f0": float(f0),
            "partials": partials,
            "amplitude": float(A_sub),
            "phase": float(self.phase_state),
            "priority": 1,
            "energy_budget": E_added,
            "stereo_mode": "CENTER",
            "payload": {},
            "state": "ACTIVE",
        }
        return req
