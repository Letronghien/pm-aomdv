#!/usr/bin/env python3
"""
Full analysis: AODV vs AOMDV vs PM-AOMDV
E1 (Density) + E2 (Speed) + E3 (Failures) + E4 (Flows)
"""
import os, glob, csv, statistics
from collections import defaultdict

DIR   = os.path.expanduser("~/pm-aomdv/results/paper_full")
PROTOS = ["AODV", "AOMDV", "PMAOMDV"]
METRICS = ["PDR_global","PDR_avg","Throughput","Delay","Jitter","NRL"]

def load(tag_prefix):
    data = defaultdict(list)
    for folder in sorted(glob.glob(os.path.join(DIR, tag_prefix + "*"))):
        tag = os.path.basename(folder)
        for proto in PROTOS:
            f = os.path.join(folder, f"{proto}_metrics.csv")
            if not os.path.exists(f): continue
            with open(f) as fh:
                for row in csv.reader(fh):
                    if not row or row[0].startswith("Protocol") or len(row)<13: continue
                    try:
                        nrl = float(row[12])
                        data[(proto,tag)].append({
                            "PDR_global": float(row[7]),
                            "PDR_avg":    float(row[8]),
                            "Throughput": float(row[9]),
                            "Delay":      float(row[10]),
                            "Jitter":     float(row[11]),
                            "NRL":        nrl if nrl < 500 else None,
                        })
                    except: pass
    return data

def mv(vals):
    v = [x for x in vals if x is not None]
    return (statistics.mean(v), statistics.stdev(v), len(v)) if len(v)>1 else (None,None,0)

def levene_F(a, b):
    a=[x for x in a if x is not None]; b=[x for x in b if x is not None]
    if len(a)<2 or len(b)<2: return None
    ma=statistics.median(a); mb=statistics.median(b)
    za=[abs(x-ma) for x in a]; zb=[abs(x-mb) for x in b]
    mza=statistics.mean(za); mzb=statistics.mean(zb)
    g=statistics.mean(za+zb)
    ssb=len(za)*(mza-g)**2+len(zb)*(mzb-g)**2
    ssw=sum((z-mza)**2 for z in za)+sum((z-mzb)**2 for z in zb)
    return (ssb/ssw)*(len(za)+len(zb)-2) if ssw>0 else None

def sig(F):
    if F is None: return "n.s."
    if F>10.83: return "p<0.001***"
    if F>7.08:  return "p<0.01**"
    if F>3.99:  return "p<0.05*"
    return f"p~{0.05:.2f} n.s." if F<3 else "p~0.05"

def pct(a, b, higher_better=True):
    if a and b and a!=0:
        d = (b-a)/a*100
        return f"{d:+.1f}%" if not higher_better else f"{-d:+.1f}%"
    return "n/a"

SEP = "="*78

def analyze_exp(data, tags, exp_name, var_label, var_vals):
    print(f"\n{SEP}\n  {exp_name}\n{SEP}")
    
    for tag, val in zip(sorted(tags), var_vals):
        print(f"\n  [{tag}]  ({var_label}={val})")
        
        vals = {}
        for p in PROTOS:
            rows = data.get((p,tag),[])
            vals[p] = {m: [r[m] for r in rows] for m in METRICS}
        
        for m in METRICS:
            ao_m,ao_s,ao_n  = mv(vals["AODV"][m])
            md_m,md_s,md_n  = mv(vals["AOMDV"][m])
            pm_m,pm_s,pm_n  = mv(vals["PMAOMDV"][m])
            
            F1 = levene_F(vals["AODV"][m], vals["PMAOMDV"][m])
            F2 = levene_F(vals["AOMDV"][m], vals["PMAOMDV"][m])
            vr1 = (pm_s/ao_s)  if ao_s  and ao_s>0  else None
            vr2 = (pm_s/md_s)  if md_s  and md_s>0  else None
            
            hi = m in ["PDR_global","PDR_avg","Throughput"]
            d1 = f"{(pm_m-ao_m)/ao_m*100:+.1f}%" if ao_m and pm_m else "n/a"
            d2 = f"{(pm_m-md_m)/md_m*100:+.1f}%" if md_m and pm_m else "n/a"
            
            vr1s = f"{vr1:.2f}" if vr1 else "-"
            vr2s = f"{vr2:.2f}" if vr2 else "-"
            F1s  = f"F={F1:.2f}" if F1 else "-"
            F2s  = f"F={F2:.2f}" if F2 else "-"
            
            print(f"    {m:12s}  AO={ao_m:.4f}±{ao_s:.4f}  MD={md_m:.4f}±{md_s:.4f}  PM={pm_m:.4f}±{pm_s:.4f}")
            print(f"               vsAODV: Δ={d1:>7s}  vr={vr1s}  {sig(F1):12s}  {F1s}")
            print(f"               vsAOMDV:Δ={d2:>7s}  vr={vr2s}  {sig(F2):12s}  {F2s}")

# ── Load all experiments ───────────────────────────────────────────────
print("Loading data...")
d1 = load("E1_"); e1_tags = sorted(set(t for (_,t) in d1))
d2 = load("E2_"); e2_tags = sorted(set(t for (_,t) in d2))
d3 = load("E3_"); e3_tags = sorted(set(t for (_,t) in d3))
d4 = load("E4_"); e4_tags = sorted(set(t for (_,t) in d4))

print(f"E1 tags: {e1_tags}")
print(f"E2 tags: {e2_tags}")
print(f"E3 tags: {e3_tags}")
print(f"E4 tags: {e4_tags}")
for exp,d in [("E1",d1),("E2",d2),("E3",d3),("E4",d4)]:
    for (p,t) in sorted(d.keys()):
        n = len(d[(p,t)])
        if n < 28: print(f"  [WARN] {exp}/{t}/{p}: only {n} seeds!")

# ── Per-experiment analysis ────────────────────────────────────────────
analyze_exp(d1, e1_tags, "E1: Network Density",    "nNodes", [30,50,80,100])
analyze_exp(d2, e2_tags, "E2: UAV Speed (m/s)",    "speed",  [5,10,15,20])
analyze_exp(d3, e3_tags, "E3: Node Failures",       "nFailed",[0,4,8,12])
analyze_exp(d4, e4_tags, "E4: Traffic Flows",       "nFlows", [5,10,15,20])

# ── GLOBAL SUMMARY ────────────────────────────────────────────────────
print(f"\n\n{SEP}\n  GLOBAL SUMMARY (all E1+E2+E3+E4, n=240 per protocol)\n{SEP}")
all_ = {p:[] for p in PROTOS}
for d in [d1,d2,d3,d4]:
    for (p,t),rows in d.items():
        all_[p].extend(rows)

print(f"\n  Sample sizes: " + "  ".join(f"{p}={len(all_[p])}" for p in PROTOS))

for m in METRICS:
    ao_v  = [r[m] for r in all_["AODV"]    if r.get(m) is not None]
    md_v  = [r[m] for r in all_["AOMDV"]   if r.get(m) is not None]
    pm_v  = [r[m] for r in all_["PMAOMDV"] if r.get(m) is not None]
    ao_m,ao_s,_ = mv(ao_v); md_m,md_s,_ = mv(md_v); pm_m,pm_s,_ = mv(pm_v)
    F1=levene_F(ao_v,pm_v); F2=levene_F(md_v,pm_v)
    vr1=(pm_s/ao_s) if ao_s and ao_s>0 else None
    vr2=(pm_s/md_s) if md_s and md_s>0 else None
    d_ao = f"{(pm_m-ao_m)/ao_m*100:+.1f}%" if ao_m and pm_m else "n/a"
    d_md = f"{(pm_m-md_m)/md_m*100:+.1f}%" if md_m and pm_m else "n/a"
    vr1s = f"{vr1:.2f}" if vr1 is not None else "-"
    vr2s = f"{vr2:.2f}" if vr2 is not None else "-"
    F1s  = f"{F1:.2f}"  if F1  is not None else "-"
    F2s  = f"{F2:.2f}"  if F2  is not None else "-"
    print(f"\n  {m}")
    print(f"    AODV={ao_m:.4f}±{ao_s:.4f}  AOMDV={md_m:.4f}±{md_s:.4f}  PM={pm_m:.4f}±{pm_s:.4f}")
    print(f"    PM vs AODV:  Δ={d_ao:>7s}  VarRatio={vr1s}  F={F1s}  {sig(F1)}")
    print(f"    PM vs AOMDV: Δ={d_md:>7s}  VarRatio={vr2s}  F={F2s}  {sig(F2)}")

# ── TABLE FOR PAPER ───────────────────────────────────────────────────
print(f"\n\n{SEP}\n  TABLE FOR PAPER: PM-AOMDV vs AOMDV by experiment condition\n{SEP}")
print(f"{'Exp':8s} {'Cond':10s} {'PDR_AO':>8s} {'PDR_MD':>8s} {'PDR_PM':>8s} {'ΔDelay':>8s} {'VarRatio':>9s} {'F':>7s} {'Sig':12s}")
print("-"*78)
for exp_name, d, tags, vals in [
    ("E1","nNodes",d1,e1_tags,[30,50,80,100]),
    ("E2","speed", d2,e2_tags,[5,10,15,20]),
    ("E3","fail",  d3,e3_tags,[0,4,8,12]),
    ("E4","flows", d4,e4_tags,[5,10,15,20]),
]:
    for tag, val in zip(sorted(tags), vals):
        ao_v=[r["PDR_global"] for r in d.get(("AODV",tag),[])]
        md_v=[r["PDR_global"] for r in d.get(("AOMDV",tag),[])]
        pm_v=[r["PDR_global"] for r in d.get(("PMAOMDV",tag),[])]
        dl_md=[r["Delay"] for r in d.get(("AOMDV",tag),[])]
        dl_pm=[r["Delay"] for r in d.get(("PMAOMDV",tag),[])]
        ao_m,_,_ = mv(ao_v); md_m,md_s,_ = mv(md_v); pm_m,pm_s,_ = mv(pm_v)
        dl_md_m,_,_ = mv(dl_md); dl_pm_m,_,_ = mv(dl_pm)
        F = levene_F(md_v,pm_v)
        vr = (pm_s/md_s) if md_s and md_s>0 else None
        d_delay = f"{(dl_pm_m-dl_md_m)/dl_md_m*100:+.1f}%" if dl_md_m and dl_pm_m else "n/a"
        vrs = f"{vr:.2f}" if vr else "-"
        Fs  = f"{F:.2f}" if F else "-"
        ao_s2 = f"{ao_m:.3f}" if ao_m else "-"
        md_s2 = f"{md_m:.3f}" if md_m else "-"
        pm_s2 = f"{pm_m:.3f}" if pm_m else "-"
        print(f"{exp_name:8s} {str(val):10s} {ao_s2:>8s} {md_s2:>8s} {pm_s2:>8s} {d_delay:>8s} {vrs:>9s} {Fs:>7s} {sig(F):12s}")

print("\nDone!")
