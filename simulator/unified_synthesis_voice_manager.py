"""Unified Synthesis Voice Manager (USVM)."""
import numpy as np
from energy_budget import apply_budget

EPS_F = 0.03  # tolerancia relativa de frecuencia para dedup/fusion


def _freq_close(a, b, eps=EPS_F):
    if a is None or b is None:
        return False
    if a <= 0 or b <= 0:
        return False
    return abs(a - b) / max(a, b) < eps


class USVM:
    def __init__(self, fs):
        self.fs = fs
        self.voices = {}  # voice_id -> state
        self.phase_state = {}  # freq -> phase
        self.next_voice = 1
        self.state = "IDLE"

    def _dedup(self, reqs):
        # deduplicar por (event_id, type, f0) con tolerancia relativa
        out = []
        for r in reqs:
            merged = False
            for o in out:
                if r["type"] == o["type"] and r.get("event_id") == o.get("event_id") and _freq_close(r.get("f0"), o.get("f0")):
                    # fusionar parciales por fasor
                    if r["type"] == "GENERATE":
                        o["partials"] = self._merge_partials(o.get("partials", []), r.get("partials", []))
                    # energia suma
                    o["energy_budget"] = o.get("energy_budget", 0) + r.get("energy_budget", 0)
                    merged = True
                    break
            if not merged:
                out.append(dict(r))
        return out

    def _merge_partials(self, a, b):
        # fusionar parciales con freq cercanas por suma fasorial
        res = [dict(p) for p in a]
        for pb in b:
            found = False
            for pa in res:
                if _freq_close(pa["freq"], pb["freq"]):
                    # suma fasorial
                    Sa = pa["amp"] * np.exp(1j * pa["phase"])
                    Sb = pb["amp"] * np.exp(1j * pb["phase"])
                    Stot = Sa + Sb
                    pa["amp"] = float(abs(Stot))
                    pa["phase"] = float(np.angle(Stot))
                    found = True
                    break
            if not found:
                res.append(dict(pb))
        return res

    def _group_compatible(self, reqs):
        # agrupar solicitudes con f0 cercano (< eps) fusionando; las que estan entre eps y 1 semitono quedan separadas
        groups = []
        for r in reqs:
            placed = False
            for g in groups:
                if _freq_close(r.get("f0"), g.get("f0")) and r["type"] == g["type"]:
                    g["partials"] = self._merge_partials(g.get("partials", []), r.get("partials", []))
                    g["energy_budget"] = g.get("energy_budget", 0) + r.get("energy_budget", 0)
                    # prioridad maxima
                    g["priority"] = max(g.get("priority", 0), r.get("priority", 0))
                    placed = True
                    break
            if not placed:
                groups.append(dict(r))
        return groups

    def process(self, requests, x_block, fs=None, amount=1.0):
        if fs is not None:
            self.fs = fs
        x_block = np.asarray(x_block, float)
        N = len(x_block)
        if not requests:
            self.state = "IDLE"
            return np.zeros(N), {"voices": 0, "budget": {}}

        reqs = [r for r in requests if r is not None]
        # dedup
        reqs = self._dedup(reqs)
        # group compatible
        reqs = self._group_compatible(reqs)
        # ordenar por prioridad descendente
        reqs.sort(key=lambda r: r.get("priority", 0), reverse=True)

        # sintetizar contribucion por motor
        contrib_by_motor = {}
        all_v = np.zeros(N)
        t = np.arange(N) / self.fs
        for r in reqs:
            motor = r.get("component_id", "unknown")
            if r["type"] == "REINFORCE":
                sig = r.get("payload", {}).get("signal", None)
                gain = r.get("payload", {}).get("gain", r.get("amplitude", 0.0))
                if sig is None:
                    continue
                sig = np.asarray(sig, float)
                if len(sig) != N:
                    # remuestrear/truncar simple
                    sig = np.resize(sig, N)
                v = gain * sig
            elif r["type"] == "GENERATE":
                v = np.zeros(N)
                for p in r.get("partials", []):
                    f = p["freq"]
                    a = p["amp"]
                    ph0 = p["phase"]
                    if f not in self.phase_state:
                        self.phase_state[f] = ph0
                    else:
                        self.phase_state[f] = self.phase_state[f] + 0.1 * (ph0 - self.phase_state[f])
                    # avanzar fase por bloque
                    inc = 2 * np.pi * f / self.fs
                    phases = self.phase_state[f] + inc * np.arange(N)
                    v += a * np.sin(phases)
                    self.phase_state[f] = self.phase_state[f] + inc * N
            else:
                v = np.zeros(N)
            # acumular
            contrib_by_motor[motor] = contrib_by_motor.get(motor, np.zeros(N)) + v
            all_v = all_v + v

        # presupuesto global
        scaled, metrics = apply_budget(contrib_by_motor, x_block, amount=amount)
        v_final = np.zeros(N)
        for m, v in scaled.items():
            v_final = v_final + v

        info = {
            "voices": len(reqs),
            "requests": reqs,
            "budget": metrics,
            "motors": list(contrib_by_motor.keys()),
        }
        self.state = "ACTIVE" if len(reqs) > 0 else "IDLE"
        return v_final, info
