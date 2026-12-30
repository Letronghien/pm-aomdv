#!/usr/bin/env python3
"""Statistical analysis:  python3 scripts/analyze.py results/full/all_runs.csv

Comparisons are PAIRED (same seed = same trajectories and traffic), Holm-corrected over conditions.
Writes summary.csv, comparisons.csv and the figures next to the input file.
"""
import sys
from pathlib import Path

import numpy as np
import pandas as pd
from scipy import stats

METRICS = {
    "pdr": "PDR (%)",
    "delay_ms": "Mean delay (ms)",
    "delay_p95_ms": "95th percentile delay (ms)",
    "delay_p99_ms": "99th percentile delay (ms)",
    "late_100ms_pct": "Packets later than 100 ms (%)",
    "jitter_ms": "Jitter (ms)",
    "nrl": "NRL (packets/packet)",
    "nrl_bytes": "NRL (bytes/byte)",
}
NAMES = {"AODV": "AODV", "AOMDV": "AOMDV", "PMAOMDV": "PM-AOMDV", "MAXLLT": "Max-LLT", "RANDOM": "Random", "PREDICT": "Predictive (proposed)", "SIGNAL": "Signal-preemptive"}
COLOR = {"AODV": "#4477AA", "AOMDV": "#EE6677", "PMAOMDV": "#228833", "MAXLLT": "#CCBB44", "RANDOM": "#AA3377", "PREDICT": "#222222", "SIGNAL": "#66CCEE"}
MARK = {"AODV": "o", "AOMDV": "s", "PMAOMDV": "^", "MAXLLT": "D", "RANDOM": "v", "PREDICT": "*", "SIGNAL": "P"}


def half_ci(x):
    x = np.asarray(x, float)
    return stats.t.ppf(0.975, len(x) - 1) * x.std(ddof=1) / np.sqrt(len(x)) if len(x) > 1 else np.nan


def holm(p):
    p = np.asarray(p, float)
    order = np.argsort(p)
    adj = np.empty_like(p)
    run = 0.0
    for rank, i in enumerate(order):
        run = max(run, min(1.0, (len(p) - rank) * p[i]))
        adj[i] = run
    return adj


def compare(df, tag, a, tag_b, b, metric):
    """a minus b, paired by seed."""
    x = df[(df.tag == tag) & (df.protocol == a)].set_index("seed")[metric]
    y = df[(df.tag == tag_b) & (df.protocol == b)].set_index("seed")[metric]
    d = (x - y).dropna()
    if len(d) < 3:
        return None
    sd = d.std(ddof=1)
    p_t = stats.ttest_rel(x[d.index], y[d.index]).pvalue if sd > 0 else 1.0
    p_w = stats.wilcoxon(d).pvalue if (d != 0).any() else 1.0
    return dict(tag=tag, a=a, b=b, b_tag=tag_b, metric=metric, n=len(d), mean_a=x[d.index].mean(),
                mean_b=y[d.index].mean(), diff=d.mean(), ci=half_ci(d),
                diff_pct=100 * d.mean() / y[d.index].mean() if y[d.index].mean() else np.nan,
                dz=d.mean() / sd if sd > 0 else 0.0, p_t=p_t, p_wilcoxon=p_w)


def show(t):
    for _, r in t.iterrows():
        star = "*" if r.p_holm < 0.05 else " "
        print(f"  {r.tag:15s} {r.a:8s} {r.metric:15s} n={r.n:<3d} {r.mean_a:8.2f} vs {r.mean_b:8.2f}  diff {r['diff']:+7.2f} ± {r.ci:5.2f}  dz={r.dz:+.2f}  p_Holm={r.p_holm:.3f}{star}")


def main():
    src = Path(sys.argv[1])
    df = pd.read_csv(src)
    dup = df.duplicated(["tag", "protocol", "seed"])
    if dup.any():
        sys.exit(f"{dup.sum()} duplicate runs (tag, protocol, seed)")
    out = src.parent

    g = df.groupby(["tag", "protocol"])
    rows = []
    for (tag, proto), sub in g:
        r = dict(tag=tag, protocol=proto, n=len(sub))
        for m in list(METRICS) + ["hops", "paths_mean", "multi_frac", "not_shortest_frac", "not_freshest_frac", "salvaged", "ttl_drops", "rreq_orig", "rreq_proactive", "warnings", "rwarn", "switched"]:
            r[m] = sub[m].mean()
            r[m + "_ci"] = half_ci(sub[m])
        rows.append(r)
    pd.DataFrame(rows).to_csv(out / "summary.csv", index=False)

    # -- every parameter must take effect: different configurations must not give identical results --
    print("== Check that parameters take effect ==")
    base = df[df.tag == "E1_n50"]
    ref = base[base.protocol == "PREDICT"].set_index("seed")
    ok = True
    probes = [(t, "PREDICT") for t in sorted(df.tag.unique()) if t[:3] in ("E4_", "E5_", "E6_")] + [("E1_n50", p) for p in ("AOMDV", "PMAOMDV", "MAXLLT", "RANDOM")]
    for t, p in probes:
        o = df[(df.tag == t) & (df.protocol == p)].set_index("seed")
        k = o.index.intersection(ref.index)
        if len(k) and (o.loc[k, "rx"] == ref.loc[k, "rx"]).all() and np.allclose(o.loc[k, "delay_ms"], ref.loc[k, "delay_ms"]):
            if len(k) >= 10:
                print(f"  WARNING: {t}/{p} is identical to the PREDICT baseline over {len(k)} seeds: the parameter has no effect")
                ok = False
            else:
                print(f"  Note: {t}/{p} equals the PREDICT baseline, but with only {len(k)} seeds; check again after the full campaign")
    print("  OK" if ok else "  FAILED: do not use these results")

    comps = []
    for tag in sorted(df.tag.unique()):
        ps = set(df[df.tag == tag].protocol)
        for a, b in [("PREDICT", "AOMDV"), ("PREDICT", "AODV"), ("PREDICT", "PMAOMDV"), ("PREDICT", "MAXLLT"), ("PREDICT", "SIGNAL"), ("SIGNAL", "AOMDV"), ("AOMDV", "AODV"), ("PMAOMDV", "AOMDV"), ("MAXLLT", "AOMDV")]:
            if {a, b} <= ps:
                comps += [compare(df, tag, a, tag, b, m) for m in METRICS]
        if tag[:3] in ("E4_", "E5_", "E6_"):
            comps += [compare(df, tag, p, "E1_n50", p, m) for p in sorted(ps) for m in METRICS]
            if ps == {"PREDICT"}:  # variants of the method against AOMDV at the baseline condition
                comps += [compare(df, tag, "PREDICT", "E1_n50", "AOMDV", m) for m in METRICS]
    c = pd.DataFrame([x for x in comps if x])
    if len(c):
        c["p_holm"] = np.nan
        c["same"] = c.tag == c.b_tag
        for _, idx in c.groupby(["same", "a", "b", "metric"]).groups.items():
            c.loc[idx, "p_holm"] = holm(c.loc[idx, "p_t"])
        c.to_csv(out / "comparisons.csv", index=False)
        same = c.tag == c.b_tag
        for a_, b_ in [("PREDICT", "AOMDV"), ("PREDICT", "AODV"), ("PMAOMDV", "AOMDV")]:
            print(f"\n== {a_} vs {b_}, same condition (paired difference ± 95% CI half-width) ==")
            t = c[same & (c.a == a_) & (c.b == b_) & c.metric.isin(["pdr", "delay_ms", "late_100ms_pct", "nrl"])]
            show(t)
        print("\n== Variants vs the baseline configuration E1_n50 ==")
        show(c[~same & (c.a == c.b) & c.metric.isin(["pdr", "late_100ms_pct", "nrl"])])
    figures(df, out)
    print(f"\nWrote summary.csv, comparisons.csv and figures to {out}")


def figures(df, out):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    plt.rcParams.update({"font.size": 9, "axes.grid": True, "grid.alpha": 0.3, "axes.spines.top": False, "axes.spines.right": False})
    exps = {
        "E1": ("Number of UAVs", [(30, "E1_n30"), (50, "E1_n50"), (80, "E1_n80"), (100, "E1_n100")]),
        "E2": ("Mean speed (m/s)", [(5, "E2_v5"), (10, "E2_v10"), (15, "E1_n50"), (20, "E2_v20"), (30, "E2_v30")]),
        "E3": ("Number of flows", [(5, "E3_f5"), (10, "E1_n50"), (20, "E3_f20"), (30, "E3_f30")]),
    }
    for e, (xlabel, pts) in exps.items():
        pts = [q for q in pts if q[1] in set(df.tag)]
        if len(pts) < 2:
            continue
        fig, ax = plt.subplots(1, 3, figsize=(7.2, 2.5))
        for a, m in zip(ax, ["pdr", "delay_ms", "nrl"]):
            for p in [q for q in NAMES if q != "RANDOM"]:
                xy = [(x, df[(df.tag == t) & (df.protocol == p)][m]) for x, t in pts]
                xy = [(x, v) for x, v in xy if len(v)]
                if len(xy) < 2:
                    continue
                a.errorbar([x for x, _ in xy], [v.mean() for _, v in xy], yerr=[half_ci(v) for _, v in xy],
                           marker=MARK[p], ms=4, lw=1.2, capsize=2, color=COLOR[p], label=NAMES[p])
            a.set_xlabel(xlabel)
            a.set_ylabel(METRICS[m])
        h, l = ax[0].get_legend_handles_labels()  # shared by the three panels
        fig.legend(h, l, ncol=6, loc="upper center", frameon=False)
        fig.tight_layout(rect=(0, 0, 1, 0.9))
        fig.savefig(out / f"fig_{e}.png", dpi=600)
        fig.savefig(out / f"fig_{e}.pdf")
        plt.close(fig)


if __name__ == "__main__":
    main()
