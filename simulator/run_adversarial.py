import os, sys, json
sys.path.insert(0, os.path.dirname(__file__))
import numpy as np
from signal_generator import *
from acbre_simulator import ACBRESimulator
from metrics import energy, thd, continuity
from stereo_integrity import metrics as stmetrics
from unified_synthesis_voice_manager import USVM
from energy_budget import apply_budget

FS = 48000
def run(xL, xR, controls=(0.6,0.5,0.5,0.5), bs=512):
    sim = ACBRESimulator(FS, block_size=bs)
    sim.set_controls(*controls)
    yL, yR, info = sim.process(np.asarray(xL,float), np.asarray(xR,float))
    return yL, yR, info

scenarios = {}
def record(name, xL, xR):
    yL, yR, info = run(xL, xR)
    sc = {
        "len": len(xL),
        "E_in": float(np.mean(xL**2)),
        "E_out": float(np.mean(yL**2)),
        "peak_in": float(np.max(np.abs(xL))),
        "peak_out": float(np.max(np.abs(yL))),
        "continuity": float(np.max(np.abs(np.diff(yL)))) if len(yL)>1 else 0.0,
        "corr_LR_out": float(np.corrcoef(yL,yR)[0,1]) if np.std(yL)>0 and np.std(yR)>0 else 0.0,
    }
    if "blocks" in info:
        b = info["blocks"][-1]["usvm"]["budget"]
        sc["B_total"]=b.get("B_total"); sc["B_used"]=b.get("B_used"); sc["scale"]=b.get("scale"); sc["cov"]=b.get("cov_xv")
    scenarios[name]=sc
    print(name, sc)

# 1 seno puro
x = sine(60.0, FS, 1.0); record("sine60", x, x)
# 2 seno + armonicos
x = harmonics(60.0, FS, 1.0); record("harm60", x, x)
# 3 bombo
x = kick(FS, 1.0); record("kick", x, x)
# 4 bajo electrico
x = electric_bass(60.0, FS, 1.0); record("ebass", x, x)
# 5 bajo ataque rapido
t=np.arange(int(1*FS))/FS; x=np.exp(-t*5)*np.sin(2*np.pi*60*t); record("fastdecay", x, x)
# 6 fundamental debil
x = weak_fundamental(60.0, FS, 1.0); record("weakfund", x, x)
# 7 fundamental ausente
x = missing_fundamental(60.0, FS, 1.0); record("missingfund", x, x)
# 8 dos fundamentales
x = two_fundamentals(60.0, 90.0, FS, 1.0); record("two_f0", x, x)
# 9 ruido
x = noise(FS, 1.0, level=0.1); record("noise", x, x)
# 10 clipping
x = clipping(sine(60.0, FS, 1.0)*1.5); record("clipping", x, x)
# 11 estereo correlacionado
x = sustained_bass(60.0, FS, 1.0); L,R = x.copy(), 0.9*x.copy(); 
yL,yR,info = run(L,R); 
scenarios["stereo_corr"]={"corr_in":float(np.corrcoef(L,R)[0,1]),"corr_out":float(np.corrcoef(yL,yR)[0,1])}
print("stereo_corr", scenarios["stereo_corr"])
# 12 estereo decorrelacionado
rng=np.random.default_rng(0); L=sustained_bass(60.0,FS,1.0); R=noise(FS,1.0,level=0.05)
yL,yR,info=run(L,R); scenarios["stereo_dec"]={"corr_out":float(np.corrcoef(yL,yR)[0,1])}; print("stereo_dec",scenarios["stereo_dec"])
# 13 diferencias de fase entre canales
L=sine(60.0,FS,1.0,phase=0); R=sine(60.0,FS,1.0,phase=np.pi/2); record("phase_diff", L, R)
# 14 silencio
x=silence(1.0,FS); record("silence", x, x)
# 15 barrido
x=sweep(30,200,FS,1.0); record("sweep", x, x)
# 16 cambio brusco
x=freq_step(60.0,120.0,FS,1.0); record("freqstep", x, x)
# 17 fs 44100
# handled separately
# 18 tamaños de bloque
for bs in [64,128,1024]:
    x=sustained_bass(60.0,FS,0.5)
    sim=ACBRESimulator(FS,block_size=bs); sim.set_controls(0.5,0.5,0.5,0.5)
    yL,yR,info=sim.process(x,x)
    print("bs",bs,"len",len(yL),"cont",float(np.max(np.abs(np.diff(yL)))))

# fs 44100 test
sim=ACBRESimulator(44100,block_size=512); sim.set_controls(0.5,0.5,0.5,0.5)
x=sustained_bass(60.0,44100,1.0)
yL,yR,info=sim.process(x,x)
print("fs44100 cont", float(np.max(np.abs(np.diff(yL)))))

# amount sweep continuity
for a in [0.0,0.5,1.0]:
    sim=ACBRESimulator(FS,block_size=512); sim.set_controls(a,0.5,0.5,0.5)
    yL,yR,info=sim.process(sustained_bass(60.0,FS,1.0),sustained_bass(60.0,FS,1.0))
    print("amount",a,"Eout",float(np.mean(yL**2)))

# USVM close-frequency fusion test
usvm=USVM(FS)
reqs=[
 {"type":"GENERATE","event_id":1,"component_id":"hre","f0":60.0,"partials":[{"freq":60.0,"amp":0.5,"phase":0.0}],"amplitude":0.5,"phase":0.0,"priority":2,"energy_budget":0.01,"stereo_mode":"CENTER","payload":{},"state":"ACTIVE"},
 {"type":"GENERATE","event_id":2,"component_id":"fre","f0":61.0,"partials":[{"freq":61.0,"amp":0.3,"phase":0.0}],"amplitude":0.3,"phase":0.0,"priority":3,"energy_budget":0.01,"stereo_mode":"CENTER","payload":{},"state":"ACTIVE"},
]
v,info=usvm.process(reqs,np.zeros(512),fs=FS)
print("USVM voices (close freqs):", info["voices"])

with open(os.path.join(os.path.dirname(__file__),"report","adversarial.json"),"w") as f:
    json.dump(scenarios,f,indent=2,default=str)
print("done")
