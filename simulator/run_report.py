import os, sys, json
sys.path.insert(0, os.path.dirname(__file__))
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from signal_generator import *
from yin_detector import yin
from mpm_detector import mpm
from bass_event_intelligence import BassEventIntelligence
from acbre_simulator import ACBRESimulator
from metrics import energy, thd, continuity
from stereo_integrity import metrics as stmetrics

FS = 48000
FIG = os.path.join(os.path.dirname(__file__), "report", "figures")
os.makedirs(FIG, exist_ok=True)

results = {}

# 1. Frequency detection errors
freqs = [25, 40, 60, 80, 100, 120, 150, 200]
yin_errs = []; mpm_errs = []
for f in freqs:
    x = sine(f, FS, 1.0)
    fe_y, _ = yin(x[:4096], FS, f_min=20, f_max=250)
    fe_m, _ = mpm(x[:2048], FS, f_min=20, f_max=250)
    yin_errs.append(abs(fe_y - f)/f*100 if fe_y else float('nan'))
    mpm_errs.append(abs(fe_m - f)/f*100 if fe_m else float('nan'))
results["freq_err_yin"] = dict(zip(freqs, yin_errs))
results["freq_err_mpm"] = dict(zip(freqs, mpm_errs))

fig, ax = plt.subplots()
ax.plot(freqs, yin_errs, 'o-', label='YIN')
ax.plot(freqs, mpm_errs, 's-', label='MPM')
ax.set_xlabel('Frecuencia (Hz)'); ax.set_ylabel('Error relativo (%)')
ax.set_title('Error de deteccion de frecuencia'); ax.legend(); ax.grid(True)
fig.savefig(os.path.join(FIG, "freq_error.png")); plt.close(fig)

# 2. Waveform comparison
x = sustained_bass(60.0, FS, 1.0)
sim = ACBRESimulator(FS, block_size=512)
sim.set_controls(amount=0.6, depth=0.5, punch=0.5, harmonics=0.5)
yL, yR, info = sim.process(x, x)
fig, ax = plt.subplots(2, 1, figsize=(10,6))
ax[0].plot(x[:2000], label='original'); ax[0].plot(yL[:2000], label='ACBRE', alpha=0.7)
ax[0].legend(); ax[0].set_title('Forma de onda (primeros 2000 samples)')
ax[1].plot(yL[:2000]-x[:2000], label='contribucion v', color='r')
ax[1].legend()
fig.savefig(os.path.join(FIG, "waveform.png")); plt.close(fig)

# 3. Spectrum comparison
from numpy.fft import rfft, rfftfreq
Xo = np.abs(rfft(x * np.hanning(len(x))))
Xy = np.abs(rfft(yL * np.hanning(len(yL))))
fr = rfftfreq(len(x), 1/FS)
fig, ax = plt.subplots()
ax.plot(fr[:500], 20*np.log10(Xo[:500]+1e-9), label='original')
ax.plot(fr[:500], 20*np.log10(Xy[:500]+1e-9), label='ACBRE', alpha=0.7)
ax.set_xlim(0, 500); ax.set_xlabel('Hz'); ax.set_ylabel('dB')
ax.set_title('Espectro'); ax.legend()
fig.savefig(os.path.join(FIG, "spectrum.png")); plt.close(fig)

# 4. Energy budget metrics for amount sweep
amounts = [0.0, 0.25, 0.5, 0.75, 1.0]
budgets = []
for a in amounts:
    if a <= 1e-9:
        budgets.append({"B_total":0.0,"B_used":0.0,"scale":1.0})
        continue
    sim = ACBRESimulator(FS, block_size=512)
    sim.set_controls(amount=a, depth=0.5, punch=0.5, harmonics=0.5)
    yL, yR, info = sim.process(x, x)
    b = info["blocks"][-1]["usvm"]["budget"]
    budgets.append(b)
results["budget_sweep"] = budgets
fig, ax = plt.subplots()
ax.plot(amounts, [b["B_total"] for b in budgets], 'o-', label='B_total')
ax.plot(amounts, [b["B_used"] for b in budgets], 's-', label='B_used')
ax.set_xlabel('Amount'); ax.set_ylabel('Energia'); ax.legend(); ax.grid(True)
ax.set_title('Presupuesto energetico vs Amount')
fig.savefig(os.path.join(FIG, "budget.png")); plt.close(fig)

# 5. Stereo metrics
L, R = x.copy(), 0.5*x.copy()
sm = stmetrics(L, R)
results["stereo_metrics"] = sm

# 6. Continuity
results["continuity"] = float(continuity(yL))

# 7. THD
results["thd_original"] = float(thd(x, FS, 60.0))
results["thd_acbre"] = float(thd(yL, FS, 60.0))

# Save results
with open(os.path.join(os.path.dirname(__file__), "report", "results.json"), "w") as f:
    json.dump(results, f, indent=2, default=str)
print("Report generated. Results:", json.dumps(results, default=str)[:1000])
