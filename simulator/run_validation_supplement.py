import os, sys, json
sys.path.insert(0, os.path.dirname(__file__))
import numpy as np
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
from signal_generator import weak_fundamental
from acbre_simulator import ACBRESimulator
from energy_budget import energy
from run_remediation_validation import run_ablation, run_acbre, FS, OUT

R = json.load(open(os.path.join(OUT, "remediation_results.json")))
x = weak_fundamental(60.0, FS, 0.2)
ab = {}
for mode in ["dbe", "hre", "sre", "fre", "bei_dbe", "bei_hre", "bei_sre", "fre_hre", "usvm_full"]:
    ab[mode] = run_ablation(mode, x)
    print("ablation", mode, round(ab[mode]["E_added"], 6), round(ab[mode]["cont_norm"], 4))
ab["acbre_full"] = run_acbre(x, controls=(0.6, 0.5, 0.5, 0.5))
print("full", round(ab["acbre_full"].get("E_added",0.0), 6), round(ab["acbre_full"]["cont_norm"], 4))
R["ablation"] = ab
curve = []
for a in [0.0, 0.5, 1.0]:
    sim = ACBRESimulator(FS, block_size=512); sim.set_controls(a, 0.5, 0.5, 0.5)
    y, _, info = sim.process(x, x)
    curve.append({"amount": a, "E_out": energy(y), "E_added": energy(y - x),
                  "bypass": bool(info.get("bypass"))})
    print("amount", a, round(curve[-1]["E_out"], 6), round(curve[-1]["E_added"], 6))
R["budget"]["amount_curve"] = curve
R["budget"]["checks"]["monotonic_amount"] = all(
    curve[i]["E_out"] <= curve[i + 1]["E_out"] + 1e-9 for i in range(len(curve) - 1))
R["budget"]["checks"]["bypass_exact"] = bool(
    curve[0]["bypass"] and abs(curve[0]["E_out"] - energy(x)) < 1e-12)
json.dump(R, open(os.path.join(OUT, "remediation_results.json"), "w"), indent=2, default=str)

figdir = os.path.join(OUT, "figures")
fig, ax = plt.subplots(figsize=(6, 4))
ax.plot([c["amount"] for c in curve], [c["E_out"] for c in curve], "o-", label="E_out")
ax.plot([c["amount"] for c in curve], [c["E_added"] for c in curve], "s-", label="E_added")
ax.set_xlabel("Amount"); ax.set_ylabel("Energy"); ax.legend()
ax.set_title("Amount sweep (weak fundamental)")
fig.tight_layout(); fig.savefig(os.path.join(figdir, "remediation_amount.png"), dpi=110); plt.close(fig)
fig, ax = plt.subplots(figsize=(10, 4))
keys = list(ab.keys())
vals = [ab[k]["E_added"] for k in keys]
ax.bar(range(len(keys)), vals); ax.set_xticks(range(len(keys))); ax.set_xticklabels(keys, rotation=30)
ax.set_ylabel("Added energy E[y-x]"); ax.set_title("Ablation (weak fundamental, 0.25 s)")
fig.tight_layout(); fig.savefig(os.path.join(figdir, "remediation_ablation.png"), dpi=110); plt.close(fig)
fig, ax = plt.subplots(figsize=(6, 4))
bss = sorted(R["block_sizes"].keys(), key=int)
ax.plot([int(b) for b in bss], [R["block_sizes"][b]["cont_norm"] for b in bss], "o-")
ax.set_xscale("log", base=2); ax.set_xlabel("block size"); ax.set_ylabel("normalized continuity")
ax.set_title("ACBRE continuity vs block size (sustained bass)")
fig.tight_layout(); fig.savefig(os.path.join(figdir, "remediation_blocks.png"), dpi=110); plt.close(fig)
print("done")
