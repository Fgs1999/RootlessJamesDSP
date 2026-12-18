"""Simulador ACBRE v2.0."""
import numpy as np
from signal_generator import *
from bass_event_intelligence import BassEventIntelligence
from dynamic_bass_engine import DynamicBassEngine, lowpass
from harmonic_reconstruction import HarmonicReconstructionEngine
from subharmonic_reconstruction import SubharmonicReconstructionEngine
from fundamental_restoration import FundamentalRestorationEngine
from stereo_integrity import metrics as stereo_metrics, decide_mode, place_contribution
from unified_synthesis_voice_manager import USVM
from output_integrity import apply as oim_apply


class ACBRESimulator:
    def __init__(self, fs=48000, block_size=512):
        self.fs = fs
        self.block_size = block_size
        self.bei = BassEventIntelligence(fs)
        self.dbe = DynamicBassEngine(fs)
        self.hre = HarmonicReconstructionEngine(fs)
        self.sre = SubharmonicReconstructionEngine(fs)
        self.fre = FundamentalRestorationEngine(fs)
        self.usvm = USVM(fs)
        self.controls = {"amount": 1.0, "depth": 0.5, "punch": 0.5, "harmonics": 0.5}

    def set_controls(self, amount=1.0, depth=0.5, punch=0.5, harmonics=0.5):
        self.controls = {"amount": amount, "depth": depth, "punch": punch, "harmonics": harmonics}
        # mapear a modulos
        self.hre.K_max = max(1, int(1 + harmonics * 7))
        self.hre.p_decay = 1.0 - 0.5 * harmonics
        self.hre.f_limit = min(0.45 * self.fs, 1200 + harmonics * 800)
        pass

    def process(self, xL, xR):
        xL = np.asarray(xL, float).copy()
        xR = np.asarray(xR, float).copy()
        n = len(xL)
        amount = self.controls["amount"]
        depth = self.controls["depth"]
        punch = self.controls["punch"]
        harmonics = self.controls["harmonics"]
        if amount <= 1e-9:
            # bypass exacto
            return xL.copy(), xR.copy(), {"bypass": True}
        # ajustar DBE g_max por amount
        self.dbe.g_max_db = 6.0 * amount
        self.sre.enable_second = bool(depth > 0.8)
        outL = np.zeros(n)
        outR = np.zeros(n)
        bs = self.block_size
        info_log = []
        for start in range(0, n, bs):
            end = min(start + bs, n)
            xLb = xL[start:end]
            xRb = xR[start:end]
            mono = (xLb + xRb) / 2.0
            self.bei.push(mono)
            ev = self.bei.analyze()
            f0 = ev["f0"] if ev else None
            cls = ev["classification"] if ev else "UNKNOWN"
            periodicity = ev["periodicity"] if ev else 0.0
            event_id = ev["event_id"] if ev else None
            # DBE
            self.dbe.process(mono, fs=self.fs)
            # recompute with controls: g_max already; punch afecta transiente
            # (simplificado: DBE no expone transient boost; lo aplicamos post-hoc en v_dyn no disponible)
            reqs = []
            # DBE request manual con gain actual
            x_lp = lowpass(mono, self.fs)
            v_dyn_gain = (self.dbe.g - 1.0)
            if punch > 0 and self.bei.transient:
                v_dyn_gain *= (1.0 + punch)
            E_dyn = float(np.mean((v_dyn_gain * x_lp) ** 2))
            req_dbe = {
                "type": "REINFORCE",
                "event_id": event_id,
                "component_id": "dbe",
                "f0": f0,
                "partials": 0,
                "amplitude": float(v_dyn_gain),
                "phase": 0.0,
                "priority": 4,
                "energy_budget": E_dyn,
                "stereo_mode": "PER_CHANNEL",
                "payload": {"signal": x_lp.copy(), "gain": float(v_dyn_gain)},
                "state": "ACTIVE",
            }
            reqs.append(req_dbe)
            # SRE depth gate
            if depth < 0.1:
                self.sre.state = "INACTIVE"
            else:
                r_sre = self.sre.process(mono, f0, event_id, periodicity, cls)
                if r_sre is not None:
                    # escalar amplitud por depth
                    for p in r_sre.get("partials", []):
                        p["amp"] *= depth
                    reqs.append(r_sre)
            r_hre = self.hre.process(mono, f0, event_id)
            if r_hre is not None:
                reqs.append(r_hre)
            r_fre = self.fre.process(mono, f0, periodicity, event_id)
            if r_fre is not None:
                reqs.append(r_fre)
            # USVM
            v_mono, info = self.usvm.process(reqs, mono, fs=self.fs, amount=amount)
            # stereo placement
            sm = stereo_metrics(xLb, xRb)
            mode = decide_mode(sm)
            vL, vR = place_contribution(v_mono, mode, xLb, xRb)
            # OIM por canal
            yLb, vLp, mL = oim_apply(xLb, vL, self.fs, headroom_db=-3.0)
            yRb, vRp, mR = oim_apply(xRb, vR, self.fs, headroom_db=-3.0)
            outL[start:end] = yLb
            outR[start:end] = yRb
            info_log.append({"event": ev, "stereo_mode": mode, "usvm": info, "oimL": mL, "oimR": mR})
        return outL, outR, {"blocks": info_log}
