"""
plot_results.py - makes the three poster graphs and the results-table numbers.

Put sweep.csv and mppt.csv in the same folder as this file, then run:
    python plot_results.py
Outputs (same folder):
    graph_A_IV_PV.png      Graph A: panel I-V and P-V curve           (from sweep.csv)
    graph_B_tracking.png   Graph B: MPPT tracking with the cover test (from mppt.csv)
    graph_C_duty.png       Graph C: panel voltage and power vs duty   (from sweep.csv)
    results_table.txt      numbers for the "Observed during testing" table
A missing file is skipped; the others are still made.
Needs:  pip install pandas matplotlib numpy
"""
import os
import numpy as np
import pandas as pd
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = os.path.dirname(os.path.abspath(__file__))
NAVY, ORANGE, GREEN, GREY = "#0F2A44", "#D97706", "#2E7D32", "#6B7280"
plt.rcParams.update({"font.size": 12, "axes.spines.top": False, "figure.dpi": 100,
                     "axes.grid": True, "grid.alpha": 0.3, "font.family": "DejaVu Sans"})

COLS = {"sweep": ["t_s", "duty_pct", "Vp", "Ip", "Pp", "Vb"],
        "mppt": ["t_s", "Vp", "Ip", "Pp", "Vb", "Ib", "duty_pct", "state"]}


def load(name):
    """Read a logger file. Returns (data, marks) or (None, None) if the file is missing."""
    path = os.path.join(HERE, name + ".csv")
    if not os.path.exists(path):
        print(f"- {name}.csv not found, skipping")
        return None, None
    rows, marks = [], []
    for line in open(path, encoding="utf-8", errors="ignore"):
        line = line.strip()
        if line.startswith("#MARK,"):
            p = line.split(",")
            marks.append((float(p[1]), p[2]))
        elif line and (line[0].isdigit() or line[0] == "-"):
            p = line.split(",")
            if len(p) == len(COLS[name]):
                rows.append(p)
    df = pd.DataFrame(rows, columns=COLS[name])
    for c in df.columns:
        if c != "state":
            df[c] = pd.to_numeric(df[c], errors="coerce")
    df = df.dropna(subset=["Vp", "Ip"])
    print(f"- {name}.csv: {len(df)} data rows, {len(marks)} marks")
    return df, marks


def covered_spans(marks, t_end):
    """[(start, end, label)] for h/f marks, each ending at the next u mark (or the end)."""
    spans, open_ = [], None
    for t, k in marks:
        if k in "hf":
            if open_:
                spans.append((open_[0], t, open_[1]))
            open_ = (t, k)
        elif k == "u" and open_:
            spans.append((open_[0], t, open_[1]))
            open_ = None
    if open_:
        spans.append((open_[0], t_end, open_[1]))
    return spans


def tracking_stats(mp, marks):
    """Numbers from the MPPT run: only uncovered, charging rows, skipping the climb after
    every start (20 s) and the 10 s after each shading/cover change."""
    if mp is None or mp.empty:
        return None
    charging = mp["state"].isin(["BULK", "ABSORB", "FLOAT"])
    run = mp[charging]
    if run.empty:
        return None
    starts = mp["t_s"][charging & ~charging.shift(1, fill_value=False)].tolist()
    spans = covered_spans(marks, mp["t_s"].iloc[-1])
    first_cover = min([s for s, _, _ in spans], default=mp["t_s"].iloc[-1] + 1)

    def settled(t):
        if any(s - 1 <= t <= e + 10 for s, e, _ in spans):
            return False
        return not any(0 <= t - s0 < 20 for s0 in starts)

    ok = run[run["t_s"].apply(settled)]
    if ok.empty:
        return None
    first = ok[ok["t_s"] < first_cover]
    if first.empty:
        first = ok
    return {
        "V10": ok["Vp"].quantile(0.10), "V90": ok["Vp"].quantile(0.90),
        "I_mean": first["Ip"].mean(), "P_mean": first["Pp"].mean(), "V_mean": first["Vp"].mean(),
        "Vb_start": run["Vb"].iloc[:5].median(), "Vb_end": run["Vb"].iloc[-5:].median(),
        "duty_mean": first["duty_pct"].mean(), "n": len(ok),
    }


def graph_a(sw, ts):
    """I-V and P-V curve from the duty sweep. The panel can only be pulled down to about
    battery voltage / 0.96, so the curve covers open circuit down to about 13.5 V."""
    voc = sw.loc[sw["duty_pct"] == 0, "Vp"].max()
    d = sw[(sw["duty_pct"] > 0) & (sw["Ip"] > 0.02)].copy()
    if np.isnan(voc):
        voc = sw["Vp"].max()
    d["bin"] = (d["Vp"] / 0.25).round() * 0.25        # median of readings in 0.25 V steps
    c = d.groupby("bin").agg(V=("Vp", "median"), I=("Ip", "median")).reset_index(drop=True)
    c = pd.concat([c, pd.DataFrame({"V": [voc], "I": [0.0]})], ignore_index=True).sort_values("V")
    c["P"] = c["V"] * c["I"]
    k = c["P"].idxmax()
    mpp = c.loc[k]

    fig, ax1 = plt.subplots(figsize=(8, 5.2))
    ax1.plot(c["V"], c["I"], "-o", color=NAVY, ms=3.5, lw=1.8, label="Current (I–V)")
    ax1.set_xlabel("Panel voltage (V)")
    ax1.set_ylabel("Panel current (A)", color=NAVY)
    ax1.set_xlim(np.floor(c["V"].min()) - 0.5, voc + 0.5)
    ax1.set_ylim(0, c["I"].max() * 1.45)
    ax2 = ax1.twinx()
    ax2.plot(c["V"], c["P"], "-s", color=ORANGE, ms=3.5, lw=1.8, label="Power (P–V)")
    ax2.set_ylabel("Panel power (W)", color=ORANGE)
    ax2.set_ylim(0, mpp["P"] * 1.3)
    ax2.grid(False)
    ax2.plot(mpp["V"], mpp["P"], "*", color="red", ms=16, zorder=5)
    ax2.annotate(f"Maximum power point\n{mpp['P']:.1f} W at {mpp['V']:.1f} V",
                 (mpp["V"], mpp["P"]), xytext=(0.05, 0.18), textcoords="axes fraction",
                 arrowprops=dict(arrowstyle="->", color="red"), color="red")
    if ts:
        ax2.plot(ts["V_mean"], ts["P_mean"], "D", color=GREEN, ms=10, zorder=6,
                 label=f"MPPT operating point ({ts['P_mean']:.1f} W)")
    h1, l1 = ax1.get_legend_handles_labels()
    h2, l2 = ax2.get_legend_handles_labels()
    ax1.legend(h1 + h2, l1 + l2, loc="upper left", frameon=False)
    ax1.set_title("A. Panel I–V and P–V curve (measured)", fontweight="bold")
    fig.tight_layout()
    fig.savefig(os.path.join(HERE, "graph_A_IV_PV.png"), dpi=300)
    plt.close(fig)
    return {"Voc": voc, "Pmax": mpp["P"], "Vmp": mpp["V"], "Imp": mpp["I"]}


def graph_b(mp, marks):
    t0 = mp["t_s"].iloc[0]
    t = mp["t_s"] - t0
    spans = [(s - t0, e - t0, k) for s, e, k in covered_spans(marks, mp["t_s"].iloc[-1])]
    fig, (a1, a2) = plt.subplots(2, 1, figsize=(9, 6.4), sharex=True,
                                 gridspec_kw={"height_ratios": [1.2, 1]})
    for ax in (a1, a2):
        for s, e, k in spans:
            ax.axvspan(s, e, color=GREY, alpha=0.18 if k == "h" else 0.32, lw=0)
    for s, e, k in spans:
        a1.text((s + e) / 2, 0.97, "shaded" if k == "h" else "covered",
                transform=a1.get_xaxis_transform(), ha="center", va="top", fontsize=10, color="#374151")
    a1.plot(t, mp["Pp"], color=ORANGE, lw=1.6)
    a1.set_ylabel("Panel power (W)")
    a1.set_ylim(0, max(1.0, mp["Pp"].max()) * 1.35)
    a1.set_title("B. MPPT tracking with the panel shaded and covered", fontweight="bold")
    a2.plot(t, mp["Vp"], color=NAVY, lw=1.6, label="Panel voltage")
    a2.plot(t, mp["Vb"], color=GREEN, lw=1.6, label="Battery voltage")
    a2.set_ylabel("Voltage (V)")
    a2.set_xlabel("Time (s)")
    lo, hi = min(mp["Vb"].min(), mp["Vp"].min()), max(mp["Vb"].max(), mp["Vp"].max())
    a2.set_ylim(lo - 0.8, hi + 2.0)
    a2.legend(loc="upper center", frameon=False, ncol=2)
    a2.set_xlim(0, t.iloc[-1])
    fig.tight_layout()
    fig.savefig(os.path.join(HERE, "graph_B_tracking.png"), dpi=300)
    plt.close(fig)


def graph_c(sw):
    voc = sw.loc[sw["duty_pct"] == 0, "Vp"].max()
    d = sw[sw["duty_pct"] > 0]
    if np.isnan(voc):
        voc = d["Vp"].max()
    D = d["duty_pct"] / 100.0
    theory = np.minimum(voc, (d["Vb"] + 0.4) / D)
    k = d["Pp"].idxmax()
    fig, ax1 = plt.subplots(figsize=(8, 5.2))
    ax1.plot(d["duty_pct"], d["Vp"], "o", color=NAVY, ms=4.5, label="Panel voltage, measured")
    ax1.plot(d["duty_pct"], theory, "--", color=GREY, lw=1.8, label="Theory: (Vbat + 0.4 V) / D")
    ax1.set_xlabel("Duty cycle D (%)")
    ax1.set_ylabel("Panel voltage (V)", color=NAVY)
    ax1.set_ylim(min(d["Vp"].min(), d["Vb"].min()) - 1, voc + 1.5)
    ax2 = ax1.twinx()
    ax2.plot(d["duty_pct"], d["Pp"], "-", color=ORANGE, lw=1.8, label="Panel power, measured")
    ax2.set_ylabel("Panel power (W)", color=ORANGE)
    ax2.set_ylim(0, max(1.0, d["Pp"].max()) * 1.3)
    ax2.grid(False)
    ax2.plot(d.loc[k, "duty_pct"], d.loc[k, "Pp"], "*", color="red", ms=15)
    h1, l1 = ax1.get_legend_handles_labels()
    h2, l2 = ax2.get_legend_handles_labels()
    ax1.legend(h1 + h2, l1 + l2, loc="lower left", frameon=False)
    ax1.set_title("C. Panel voltage and power vs duty cycle", fontweight="bold")
    fig.tight_layout()
    fig.savefig(os.path.join(HERE, "graph_C_duty.png"), dpi=300)
    plt.close(fig)
    return {"Pmax_sweep": d.loc[k, "Pp"], "D_at_Pmax": d.loc[k, "duty_pct"], "Voc_sweep": voc}


def main():
    sw, _ = load("sweep")
    mp, marks = load("mppt")
    ts = tracking_stats(mp, marks)
    A = graph_a(sw, ts) if sw is not None and not sw.empty else None
    C = graph_c(sw) if sw is not None and not sw.empty else None
    if mp is not None and not mp.empty:
        graph_b(mp, marks)

    L = ["Observed during testing  (copy into the poster table)", "-" * 56]
    voc = A["Voc"] if A else (C["Voc_sweep"] if C else None)
    L.append("Panel open-circuit voltage      : " + (f"{voc:.1f} V" if voc else "need sweep.csv"))
    if ts:
        L.append(f"Panel voltage while tracking    : {ts['V10']:.1f} - {ts['V90']:.1f} V")
        L.append(f"Panel current / power           : {ts['I_mean']:.2f} A / {ts['P_mean']:.1f} W")
        L.append(f"Battery voltage while charging  : {ts['Vb_start']:.2f} -> {ts['Vb_end']:.2f} V")
    else:
        L.append("Tracking rows                   : need mppt.csv with BULK rows")
    L.append("Switching frequency             : 31.25 kHz   (fixed in code)")
    L.append("P&O step / interval             : 0.4 % / 0.2 s   (fixed in code)")
    L += ["", "Optional rows (add if there is space)", "-" * 56]
    if A:
        L.append(f"Panel maximum power (sweep)     : {A['Pmax']:.1f} W at {A['Vmp']:.1f} V, {A['Imp']:.2f} A")
    if A and ts:
        L.append(f"Tracking efficiency             : {100 * ts['P_mean'] / A['Pmax']:.0f} %  "
                 f"(MPPT power / maximum power)")
    if C:
        L.append(f"Duty at highest power (sweep)   : {C['D_at_Pmax']:.1f} %  ({C['Pmax_sweep']:.1f} W)")
    if ts:
        L.append(f"Average duty while tracking     : {ts['duty_mean']:.1f} %")
    text = "\n".join(L)
    print("\n" + text)
    open(os.path.join(HERE, "results_table.txt"), "w").write(text + "\n")
    print("\nGraphs saved as PNG files in", HERE)


if __name__ == "__main__":
    main()
