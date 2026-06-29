#!/usr/bin/env python3
"""
Phân tích 3 protocols: AODV vs AOMDV vs PMAOMDV
E1 (Network Density) + E2 (UAV Speed)
"""
import os, glob, csv
from collections import defaultdict
import statistics

RESULTS_DIR = os.path.expanduser("~/pm-aomdv/results/paper_full")
PROTOCOLS = ["AODV", "AOMDV", "PMAOMDV"]

def load_exp(tag_prefix):
    data = defaultdict(list)
    folders = glob.glob(os.path.join(RESULTS_DIR, tag_prefix + "*"))
    for folder in sorted(folders):
        tag = os.path.basename(folder)
        for proto in PROTOCOLS:
            f = os.path.join(folder, f"{proto}_metrics.csv")
            if not os.path.exists(f): continue
            with open(f) as fh:
                for row in csv.reader(fh):
                    if not row or row[0].startswith("Protocol"): continue
                    if len(row) < 13: continue
                    try:
                        nrl = float(row[12])
                        data[(proto, tag)].append({
                            "tag": tag,
                            "PDR_global": float(row[7]),
                            "PDR_avg":    float(row[8]),
                            "Throughput": float(row[9]),
                            "Delay":      float(row[10]),
                            "Jitter":     float(row[11]),
                            "NRL": nrl if nrl < 1000 else None,
                        })
                    except: pass
    return data

def st(vals):
    v = [x for x in vals if x is not None]
    if not v: return "N/A"
    return f"{statistics.mean(v):.4f}±{statistics.stdev(v):.4f}(n={len(v)})"

def mean_v(vals):
    v = [x for x in vals if x is not None]
    return statistics.mean(v) if v else None

def std_v(vals):
    v = [x for x in vals if x is not None]
    return statistics.stdev(v) if len(v) > 1 else 0

def levene_F(a, b):
    a = [x for x in a if x is not None]
    b = [x for x in b if x is not None]
    if len(a)<2 or len(b)<2: return None
    ma=statistics.median(a); mb=statistics.median(b)
    za=[abs(x-ma) for x in a]; zb=[abs(x-mb) for x in b]
    mza=statistics.mean(za); mzb=statistics.mean(zb)
    grand=statistics.mean(za+zb)
    ss_b = len(za)*(mza-grand)**2 + len(zb)*(mzb-grand)**2
    ss_w = sum((z-mza)**2 for z in za)+sum((z-mzb)**2 for z in zb)
    return (ss_b/ss_w)*(len(za)+len(zb)-2) if ss_w>0 else None

METRICS = ["PDR_global","PDR_avg","Throughput","Delay","Jitter","NRL"]

def print_exp(data, tags, title):
    print(f"\n{'='*72}\n  {title}\n{'='*72}")
    for tag in sorted(tags):
        print(f"\n  [{tag}]")
        rows = {p: [r[m] for r in data.get((p,tag),[])] for p in PROTOCOLS for m in METRICS}
        for m in METRICS:
            ao_v  = [r[m] for r in data.get(("AODV",tag),[])   if r.get(m) is not None]
            aomd_v= [r[m] for r in data.get(("AOMDV",tag),[])  if r.get(m) is not None]
            pm_v  = [r[m] for r in data.get(("PMAOMDV",tag),[]) if r.get(m) is not None]
            
            ao_m=mean_v(ao_v); aomd_m=mean_v(aomd_v); pm_m=mean_v(pm_v)
            ao_s=std_v(ao_v);  aomd_s=std_v(aomd_v);  pm_s=std_v(pm_v)
            
            sign = 1 if m in ["PDR_global","PDR_avg","Throughput"] else -1
            def pct(a,b):
                if a and b and a>0: return f"{sign*(b-a)/a*100:+.1f}%"
                return "n/a"
            
            F_ao_pm   = levene_F(ao_v,   pm_v)
            F_aomd_pm = levene_F(aomd_v, pm_v)
            vr_ao   = (pm_s/ao_s)   if ao_s   > 0 else None
            vr_aomd = (pm_s/aomd_s) if aomd_s > 0 else None
            
            Fs = f"F(AODV)={F_ao_pm:.2f}" if F_ao_pm else ""
            Fm = f"F(AOMDV)={F_aomd_pm:.2f}" if F_aomd_pm else ""
            
            print(f"    {m:12s}: AODV={ao_m:.4f}±{ao_s:.4f}  "
                  f"AOMDV={aomd_m:.4f}±{aomd_s:.4f}  "
                  f"PM={pm_m:.4f}±{pm_s:.4f}  "
                  f"[vsAODV:{pct(ao_m,pm_m)} vr={vr_ao:.2f} {Fs}]  "
                  f"[vsAOMDV:{pct(aomd_m,pm_m)} vr={vr_aomd:.2f} {Fm}]")

print("Loading E1...")
d1 = load_exp("E1_")
e1_tags = sorted(set(t for (_,t) in d1.keys()))
print(f"Tags: {e1_tags}")
for t in e1_tags:
    for p in PROTOCOLS:
        print(f"  {t}/{p}: {len(d1.get((p,t),[]))} runs")

print_exp(d1, e1_tags, "E1: Network Density")

print("\nLoading E2...")
d2 = load_exp("E2_")
e2_tags = sorted(set(t for (_,t) in d2.keys()))
print_exp(d2, e2_tags, "E2: UAV Speed")

# SUMMARY
print(f"\n\n{'='*72}\n  SUMMARY (E1+E2 all conditions combined)\n{'='*72}")
all_ = {p: [] for p in PROTOCOLS}
for d in [d1, d2]:
    for (p,t), rows in d.items():
        all_[p].extend(rows)

for m in METRICS:
    sign = 1 if m in ["PDR_global","PDR_avg","Throughput"] else -1
    ao_v   = [r[m] for r in all_["AODV"]    if r.get(m) is not None]
    aomd_v = [r[m] for r in all_["AOMDV"]   if r.get(m) is not None]
    pm_v   = [r[m] for r in all_["PMAOMDV"] if r.get(m) is not None]
    ao_m=mean_v(ao_v); aomd_m=mean_v(aomd_v); pm_m=mean_v(pm_v)
    ao_s=std_v(ao_v);  aomd_s=std_v(aomd_v);  pm_s=std_v(pm_v)
    def pct2(a,b):
        if a and b and a>0: return f"{sign*(b-a)/a*100:+.1f}%"
        return "n/a"
    F1=levene_F(ao_v,pm_v); F2=levene_F(aomd_v,pm_v)
    vr1=(pm_s/ao_s) if ao_s>0 else None
    vr2=(pm_s/aomd_s) if aomd_s>0 else None
    print(f"  {m:12s}: AODV={ao_m:.3f}±{ao_s:.3f}  AOMDV={aomd_m:.3f}±{aomd_s:.3f}  PM={pm_m:.3f}±{pm_s:.3f}")
    print(f"    vs AODV:  Δ={pct2(ao_m,pm_m)}  VarRatio={vr1:.2f}  F={F1:.2f}")
    print(f"    vs AOMDV: Δ={pct2(aomd_m,pm_m)}  VarRatio={vr2:.2f}  F={F2:.2f}")

print("\nDone!")
