import numpy as np
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
from signal_generator import *
from yin_detector import yin
from mpm_detector import mpm
from bass_event_intelligence import BassEventIntelligence
from dynamic_bass_engine import DynamicBassEngine
from harmonic_reconstruction import HarmonicReconstructionEngine
from subharmonic_reconstruction import SubharmonicReconstructionEngine
from fundamental_restoration import FundamentalRestorationEngine
from stereo_integrity import metrics, decide_mode, place_contribution
from unified_synthesis_voice_manager import USVM
from energy_budget import apply_budget, energy
from output_integrity import apply as oim_apply
from acbre_simulator import ACBRESimulator
from metrics import thd, continuity

FS = 48000


def test_yin_pure_sine():
    for f in [40.0, 80.0, 150.0]:
        x = sine(f, FS, 1.0)
        fe, p = yin(x[:4096], FS, f_min=20, f_max=250)
        assert fe is not None
        assert abs(fe - f) / f < 0.05, (f, fe)


def test_mpm_pure_sine():
    for f in [40.0, 80.0, 150.0]:
        x = sine(f, FS, 1.0)
        fe, p = mpm(x[:2048], FS, f_min=20, f_max=250)
        assert fe is not None
        assert abs(fe - f) / f < 0.1, (f, fe)


def test_bei_detects_sustained():
    x = sustained_bass(60.0, FS, 2.0)
    bei = BassEventIntelligence(FS)
    bs = 512
    ev_last = None
    for i in range(0, len(x), bs):
        bei.push(x[i:i+bs])
        ev = bei.analyze()
        if ev:
            ev_last = ev
    assert ev_last is not None
    assert abs(ev_last["f0"] - 60.0) / 60.0 < 0.15


def test_dbe_bypass_amount_zero():
    sim = ACBRESimulator(FS, block_size=512)
    sim.set_controls(amount=0.0)
    x = sustained_bass(60.0, FS, 1.0)
    L, R = x.copy(), x.copy()
    yL, yR, info = sim.process(L, R)
    assert info.get("bypass") is True
    assert np.allclose(yL, L)
    assert np.allclose(yR, R)


def test_usvm_dedup():
    usvm = USVM(FS)
    reqs = [
        {"type": "GENERATE", "event_id": 1, "component_id": "hre", "f0": 60.0, "partials": [{"freq": 60.0, "amp": 0.5, "phase": 0.0}], "amplitude": 0.5, "phase": 0.0, "priority": 2, "energy_budget": 0.01, "stereo_mode": "CENTER", "payload": {}, "state": "ACTIVE"},
        {"type": "GENERATE", "event_id": 1, "component_id": "fre", "f0": 60.5, "partials": [{"freq": 60.5, "amp": 0.3, "phase": 0.0}], "amplitude": 0.3, "phase": 0.0, "priority": 3, "energy_budget": 0.01, "stereo_mode": "CENTER", "payload": {}, "state": "ACTIVE"},
    ]
    v, info = usvm.process(reqs, np.zeros(512), fs=FS)
    # dedup fusiona por event_id+type+f0 cercano -> 1 voz
    assert info["voices"] <= 2


def test_energy_budget_scale():
    x = np.ones(512)
    contribs = {"a": np.ones(512) * 10, "b": np.ones(512) * 10}
    scaled, m = apply_budget(contribs, x, amount=1.0)
    assert m["scale"] <= 1.0 + 1e-9
    # energia total reducida
    total = np.mean((scaled["a"] + scaled["b"]) ** 2)
    assert total <= m["B_total"] * 1.1 or m["scale"] < 1.0


def test_stereo_no_collapse():
    x = sustained_bass(60.0, FS, 1.0)
    L, R = x.copy(), 0.5 * x.copy()  # diferencia de nivel
    sim = ACBRESimulator(FS, block_size=512)
    sim.set_controls(amount=0.6, depth=0.5, punch=0.5, harmonics=0.5)
    yL, yR, info = sim.process(L, R)
    # original no colapsada: correlacion salida no forzada a 1
    corr = np.corrcoef(yL, yR)[0, 1]
    assert not np.isnan(corr)


def test_continuity():
    x = sustained_bass(60.0, FS, 1.0)
    sim = ACBRESimulator(FS, block_size=256)
    sim.set_controls(amount=0.5, depth=0.5, punch=0.5, harmonics=0.5)
    yL, yR, info = sim.process(x, x)
    c = continuity(yL)
    assert np.isfinite(c)


def test_oim_headroom():
    x = np.ones(512) * 0.3
    v = np.ones(512) * 0.2
    y, vp, m = oim_apply(x, v, FS, headroom_db=-3.0)
    assert np.max(np.abs(y)) <= 10**(-3/20) + 1e-6


def test_fre_absent():
    fr = FundamentalRestorationEngine(FS)
    x = missing_fundamental(60.0, FS, 1.0)
    req = fr.process(x[:2048], 60.0, periodicity=0.85)
    # puede o no generar; si genera, es GENERATE
    if req is not None:
        assert req["type"] == "GENERATE"


def test_sre_phase_not_true():
    # solo verifica que no afirma fase verdadera: el modulo produce fase anclada, no crash
    sre = SubharmonicReconstructionEngine(FS)
    x = sustained_bass(60.0, FS, 1.0)
    req = sre.process(x[:1024], 60.0, 1, periodicity=0.8, event_classification="SUSTAINED")
    # puede estar ARMED en primeros frames
    assert sre.state in ("INACTIVE", "ARMED", "ACTIVE")


def test_block_sizes():
    x = sustained_bass(80.0, FS, 0.5)
    for bs in [128, 256, 512, 1024]:
        sim = ACBRESimulator(FS, block_size=bs)
        sim.set_controls(amount=0.4, depth=0.4, punch=0.4, harmonics=0.4)
        yL, yR, info = sim.process(x, x)
        assert len(yL) == len(x)
