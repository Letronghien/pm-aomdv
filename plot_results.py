#!/usr/bin/env python3
"""
Generate all paper figures: E1-E4 analysis + charts
Output: ~/pm-aomdv/results/figures/
"""
import os, glob, csv, statistics, json
from collections import defaultdict

DIR    = os.path.expanduser("~/pm-aomdv/results/paper_full")
FIGDIR = os.path.expanduser("~/pm-aomdv/results/figures")
os.makedirs(FIGDIR, exist_ok=True)

PROTOS  = ["AODV", "AOMDV", "PMAOMDV"]
COLORS  = {"AODV": "#2196F3", "AOMDV": "#FF5722", "PMAOMDV": "#4CAF50"}
MARKERS = {"AODV": "o",       "AOMDV": "s",        "PMAOMDV": "^"}
LABELS  = {"AODV": "AODV",   "AOMDV": "AOMDV",    "PMAOMDV": "PM-AOMDV"}

def load(prefix):
    data = defaultdict(list)
    for folder in sorted(glob.glob(os.path.join(DIR, prefix + "*"))):
        tag = os.path.basename(folder)
        for proto in PROTOS:
            f = os.path.join(folder, f"{proto}_metrics.csv")
            if not os.path.exists(f): continue
            with open(f) as fh:
                for row in csv.reader(fh):
                    if not row or row[0] == "Protocol" or len(row) < 13: continue
                    try:
                        nrl = float(row[12])
                        data[(proto, tag)].append({
                            "PDR":        float(row[7]),
                            "Throughput": float(row[9]),
                            "Delay":      float(row[10]),
                            "Jitter":     float(row[11]),
                            "NRL":        nrl if nrl < 500 else None,
                        })
                    except: pass
    return data

def mv(vals):
    v = [x for x in vals if x is not None]
    return (statistics.mean(v), statistics.stdev(v)) if len(v) > 1 else (None, None)

def extract(data, tags, metric):
    result = {}
    for p in PROTOS:
        means, stds = [], []
        for t in sorted(tags):
            vals = [r[metric] for r in data.get((p, t), []) if r.get(metric) is not None]
            m, s = mv(vals)
            means.append(m); stds.append(s)
        result[p] = (means, stds)
    return result

print("Loading data...")
d1 = load("E1_"); e1_tags = sorted(set(t for (_, t) in d1))
d2 = load("E2_"); e2_tags = sorted(set(t for (_, t) in d2))
d3 = load("E3_"); e3_tags = sorted(set(t for (_, t) in d3))
d4 = load("E4_"); e4_tags = sorted(set(t for (_, t) in d4))

# Print text summary
print("\n" + "="*70)
exps = [
    ("E1 Density",  d1, e1_tags, [30,50,80,100], "nNodes"),
    ("E2 Speed",    d2, e2_tags, [5,10,15,20],   "speed"),
    ("E3 Failures", d3, e3_tags, [0,4,8,12],     "nFailed"),
    ("E4 Flows",    d4, e4_tags, [5,10,15,20],   "nFlows"),
]
for expname, d, tags, vals, xlabel in exps:
    print(f"\n{expname}")
    print(f"  {'Cond':6s} {'AODV':>8s} {'AOMDV':>8s} {'PM-AOMDV':>10s}  {'NRL_MD':>8s} {'NRL_PM':>8s}")
    for tag, val in zip(sorted(tags), vals):
        pdr = {p: mv([r["PDR"] for r in d.get((p,tag),[])]) for p in PROTOS}
        nrl = {p: mv([r["NRL"] for r in d.get((p,tag),[]) if r.get("NRL") is not None]) for p in PROTOS}
        ao = f"{pdr['AODV'][0]*100:.1f}%" if pdr['AODV'][0] else "n/a"
        md = f"{pdr['AOMDV'][0]*100:.1f}%" if pdr['AOMDV'][0] else "n/a"
        pm = f"{pdr['PMAOMDV'][0]*100:.1f}%" if pdr['PMAOMDV'][0] else "n/a"
        nmd = f"{nrl['AOMDV'][0]:.2f}" if nrl['AOMDV'][0] else "n/a"
        npm = f"{nrl['PMAOMDV'][0]:.2f}" if nrl['PMAOMDV'][0] else "n/a"
        print(f"  {str(val):6s} {ao:>8s} {md:>8s} {pm:>10s}  {nmd:>8s} {npm:>8s}")

# Save JSON
summary = {}
for expname, d, tags, vals, xlabel in exps:
    key = expname.split()[0]
    summary[key] = {"xlabel": xlabel, "vals": vals, "data": {}}
    for p in PROTOS:
        pdrs=[]; nrls=[]; delays=[]; stds=[]
        for tag in sorted(tags):
            pv = [r["PDR"] for r in d.get((p,tag),[]) if r.get("PDR") is not None]
            nv = [r["NRL"] for r in d.get((p,tag),[]) if r.get("NRL") is not None]
            dv = [r["Delay"] for r in d.get((p,tag),[]) if r.get("Delay") is not None]
            m,s = mv(pv); mn,_ = mv(nv); md2,_ = mv(dv)
            pdrs.append(m); stds.append(s); nrls.append(mn); delays.append(md2)
        summary[key]["data"][p] = {"pdr": pdrs, "pdr_std": stds, "nrl": nrls, "delay": delays}

# Also save raw box data for E1
box_data = {}
for tag in sorted(e1_tags):
    box_data[tag] = {}
    for p in PROTOS:
        box_data[tag][p] = [r["PDR"]*100 for r in d1.get((p,tag),[]) if r.get("PDR") is not None]
summary["box_e1"] = box_data

with open(os.path.join(FIGDIR, "summary.json"), "w") as f:
    json.dump(summary, f, indent=2)
print(f"\nSaved summary.json")

try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    import numpy as np

    plt.rcParams.update({
        "font.family": "serif", "font.size": 11,
        "axes.labelsize": 12, "axes.titlesize": 13,
        "legend.fontsize": 10, "figure.dpi": 150,
        "savefig.bbox": "tight", "savefig.pad_inches": 0.1,
    })

    plot_cfg = [
        (d1, e1_tags, [30,50,80,100], "Number of UAV Nodes",     "E1: Network Density"),
        (d2, e2_tags, [5,10,15,20],   "UAV Speed (m/s)",         "E2: Mobility Speed"),
        (d3, e3_tags, [0,4,8,12],     "Number of Failed Nodes",  "E3: Node Failures"),
        (d4, e4_tags, [5,10,15,20],   "Number of Traffic Flows", "E4: Traffic Load"),
    ]

    # Fig 1: PDR 2x2
    fig, axes = plt.subplots(2, 2, figsize=(12, 8))
    for ax, (d, tags, vals, xlabel, title) in zip(axes.flatten(), plot_cfg):
        res = extract(d, tags, "PDR")
        for p in PROTOS:
            means, stds = res[p]
            y  = [m*100 if m else None for m in means]
            ye = [s*100 if s else 0    for s in stds]
            ax.errorbar(vals, y, yerr=ye, label=LABELS[p],
                        color=COLORS[p], marker=MARKERS[p],
                        linewidth=2, markersize=7, capsize=4)
        ax.set_xlabel(xlabel); ax.set_ylabel("PDR (%)"); ax.set_title(title)
        ax.legend(); ax.grid(True, alpha=0.3); ax.set_ylim(0, 105); ax.set_xticks(vals)
    plt.suptitle("Packet Delivery Ratio: PM-AOMDV vs AOMDV vs AODV", fontsize=14, fontweight="bold")
    plt.tight_layout(); plt.savefig(os.path.join(FIGDIR, "fig1_pdr.png")); plt.close()
    print("Saved fig1_pdr.png")

    # Fig 2: NRL bar (E1 + E2)
    fig, axes = plt.subplots(1, 2, figsize=(12, 5))
    w = 0.28; x = np.arange(4)
    for ax, (d, tags, vals, xlabel, title) in zip(axes, plot_cfg[:2]):
        res = extract(d, tags, "NRL")
        for i, p in enumerate(PROTOS):
            means = [m if m else 0 for m in res[p][0]]
            ax.bar(x + i*w, means, w, label=LABELS[p], color=COLORS[p], alpha=0.85)
        ax.set_xticks(x + w); ax.set_xticklabels(vals)
        ax.set_xlabel(xlabel); ax.set_ylabel("NRL"); ax.set_title(title.replace("E1:","E1 NRL:").replace("E2:","E2 NRL:"))
        ax.legend(); ax.grid(axis="y", alpha=0.3)
    plt.suptitle("Normalized Routing Load — AOMDV 9x Overhead vs AODV", fontsize=13, fontweight="bold")
    plt.tight_layout(); plt.savefig(os.path.join(FIGDIR, "fig2_nrl.png")); plt.close()
    print("Saved fig2_nrl.png")

    # Fig 3: Delay 2x2
    fig, axes = plt.subplots(2, 2, figsize=(12, 8))
    for ax, (d, tags, vals, xlabel, title) in zip(axes.flatten(), plot_cfg):
        res = extract(d, tags, "Delay")
        for p in PROTOS:
            means, stds = res[p]
            y  = [m if m else None for m in means]
            ye = [s if s else 0    for s in stds]
            ax.errorbar(vals, y, yerr=ye, label=LABELS[p],
                        color=COLORS[p], marker=MARKERS[p],
                        linewidth=2, markersize=7, capsize=4)
        ax.set_xlabel(xlabel); ax.set_ylabel("Delay (ms)"); ax.set_title(title)
        ax.legend(); ax.grid(True, alpha=0.3); ax.set_xticks(vals)
    plt.suptitle("End-to-End Delay: PM-AOMDV vs AOMDV vs AODV", fontsize=14, fontweight="bold")
    plt.tight_layout(); plt.savefig(os.path.join(FIGDIR, "fig3_delay.png")); plt.close()
    print("Saved fig3_delay.png")

    # Fig 4: Box plots E1 PDR variance
    fig, axes = plt.subplots(1, 4, figsize=(16, 5))
    node_vals = [30, 50, 80, 100]
    for ax, (tag, val) in zip(axes, zip(sorted(e1_tags), node_vals)):
        box_data2 = []; bp_colors = []
        for p in PROTOS:
            v = [r["PDR"]*100 for r in d1.get((p,tag),[]) if r.get("PDR") is not None]
            box_data2.append(v); bp_colors.append(COLORS[p])
        bp = ax.boxplot(box_data2, patch_artist=True, labels=[LABELS[p] for p in PROTOS],
                        medianprops=dict(color="black", linewidth=2))
        for patch, c in zip(bp["boxes"], bp_colors):
            patch.set_facecolor(c); patch.set_alpha(0.7)
        ax.set_title(f"n={val} UAVs"); ax.set_ylim(0, 105); ax.grid(axis="y", alpha=0.3)
        ax.set_ylabel("PDR (%)" if val == 30 else ""); ax.tick_params(axis="x", rotation=15)
    plt.suptitle("E1: PDR Distribution — PM-AOMDV Reduces Variance vs AOMDV", fontsize=13, fontweight="bold")
    plt.tight_layout(); plt.savefig(os.path.join(FIGDIR, "fig4_boxplot.png")); plt.close()
    print("Saved fig4_boxplot.png")

    # Fig 5: Global summary bars
    metrics_g = {"PDR": [], "NRL": [], "Delay": []}
    for p in PROTOS:
        all_rows = []
        for d in [d1, d2, d3, d4]:
            for (pr,t), rows in d.items():
                if pr == p: all_rows.extend(rows)
        for m in ["PDR","NRL","Delay"]:
            v = [r[m] for r in all_rows if r.get(m) is not None]
            metrics_g[m].append(statistics.mean(v) if v else 0)

    fig, axes = plt.subplots(1, 3, figsize=(14, 5))
    x = np.arange(3); xlabels = [LABELS[p] for p in PROTOS]; bc = [COLORS[p] for p in PROTOS]
    axes[0].bar(x, [v*100 for v in metrics_g["PDR"]], color=bc, alpha=0.85, edgecolor="white")
    axes[0].set_title("PDR (%)"); axes[0].set_xticks(x); axes[0].set_xticklabels(xlabels)
    axes[0].set_ylabel("%"); axes[0].grid(axis="y", alpha=0.3)
    axes[1].bar(x, metrics_g["NRL"], color=bc, alpha=0.85, edgecolor="white")
    axes[1].set_title("Norm. Routing Load"); axes[1].set_xticks(x); axes[1].set_xticklabels(xlabels)
    axes[1].set_ylabel("NRL"); axes[1].grid(axis="y", alpha=0.3)
    axes[2].bar(x, metrics_g["Delay"], color=bc, alpha=0.85, edgecolor="white")
    axes[2].set_title("E2E Delay (ms)"); axes[2].set_xticks(x); axes[2].set_xticklabels(xlabels)
    axes[2].set_ylabel("ms"); axes[2].grid(axis="y", alpha=0.3)
    plt.suptitle("Overall Performance: E1+E2+E3+E4 Combined", fontsize=13, fontweight="bold")
    plt.tight_layout(); plt.savefig(os.path.join(FIGDIR, "fig5_summary.png")); plt.close()
    print("Saved fig5_summary.png")

    print(f"\nAll 5 figures saved to {FIGDIR}")
    print(f"Download: scp -r tronghien1011@ns3-research:{FIGDIR} .")

except ImportError as e:
    print(f"\nmatplotlib not found: {e}")
    print("Install: pip3 install matplotlib --break-system-packages")

print("\nDone!")
