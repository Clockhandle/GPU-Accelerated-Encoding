#!/usr/bin/env python3
"""
GPU-Accelerated Encoding Benchmark — Visualization
Generates bar charts from results/benchmark.csv
"""

import os
import sys
import pandas as pd
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.ticker as ticker
import numpy as np

# ── Paths ────────────────────────────────────────────────────────────────────
SCRIPT_DIR  = os.path.dirname(os.path.abspath(__file__))
ROOT_DIR    = os.path.dirname(SCRIPT_DIR)
CSV_PATH    = os.path.join(ROOT_DIR, "results", "benchmark.csv")
OUT_DIR     = os.path.join(ROOT_DIR, "results", "charts")
os.makedirs(OUT_DIR, exist_ok=True)

# ── Style ────────────────────────────────────────────────────────────────────
ENCODER_COLORS = {
    "CPU-x264":   "#4C9BE8",   # blue
    "CPU-x265":   "#F4A535",   # amber
    "NVENC-H264": "#3DBE6C",   # green
    "NVENC-H265": "#E85C5C",   # red
}
RESOLUTION_ORDER = ["720p", "1080p", "4k"]
plt.rcParams.update({
    "figure.dpi": 140,
    "font.family": "DejaVu Sans",
    "axes.spines.top": False,
    "axes.spines.right": False,
    "axes.grid": True,
    "axes.grid.axis": "y",
    "grid.alpha": 0.35,
    "grid.linestyle": "--",
})

# ── Load data ────────────────────────────────────────────────────────────────
df = pd.read_csv(CSV_PATH)
df["resolution"] = pd.Categorical(df["resolution"], categories=RESOLUTION_ORDER, ordered=True)
df = df.sort_values(["resolution", "encoder"])

encoders    = df["encoder"].unique().tolist()
resolutions = RESOLUTION_ORDER

x      = np.arange(len(resolutions))
n      = len(encoders)
width  = 0.18
offsets = np.linspace(-(n - 1) / 2, (n - 1) / 2, n) * width


def grouped_bar(ax, metric_col, ylabel, title, fmt="{:.0f}", log_scale=False):
    for i, enc in enumerate(encoders):
        sub = df[df["encoder"] == enc].set_index("resolution").reindex(resolutions)
        vals = sub[metric_col].values
        bars = ax.bar(x + offsets[i], vals, width,
                      label=enc, color=ENCODER_COLORS.get(enc, "#888"),
                      edgecolor="white", linewidth=0.6, zorder=3)
        for bar, v in zip(bars, vals):
            if np.isfinite(v) and v > 0:
                ax.text(bar.get_x() + bar.get_width() / 2,
                        bar.get_height() * (1.02 if not log_scale else 1.15),
                        fmt.format(v),
                        ha="center", va="bottom", fontsize=6.5, rotation=0)
    ax.set_xticks(x)
    ax.set_xticklabels(resolutions, fontsize=11)
    ax.set_ylabel(ylabel, fontsize=10)
    ax.set_title(title, fontsize=12, fontweight="bold", pad=10)
    ax.legend(fontsize=8, framealpha=0.7)
    if log_scale:
        ax.set_yscale("log")
    ax.yaxis.set_major_formatter(ticker.FuncFormatter(lambda v, _: f"{v:,.0f}"))


# ════════════════════════════════════════════════════════════════════════════
# Chart 1 — Encoding Speed (FPS) per resolution
# ════════════════════════════════════════════════════════════════════════════
fig, ax = plt.subplots(figsize=(10, 5.5))
grouped_bar(ax, "fps", "Frames Per Second (fps)",
            "Encoding Speed by Encoder & Resolution", fmt="{:.0f}")
ax.set_xlabel("Resolution", fontsize=10)
fig.tight_layout()
out = os.path.join(OUT_DIR, "01_fps_comparison.png")
fig.savefig(out, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {out}")

# ════════════════════════════════════════════════════════════════════════════
# Chart 2 — Encode Time (ms)
# ════════════════════════════════════════════════════════════════════════════
fig, ax = plt.subplots(figsize=(10, 5.5))
grouped_bar(ax, "encode_time_ms", "Encode Time (ms)",
            "Encode Time by Encoder & Resolution", fmt="{:.0f}", log_scale=True)
ax.set_xlabel("Resolution", fontsize=10)
fig.tight_layout()
out = os.path.join(OUT_DIR, "02_encode_time.png")
fig.savefig(out, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {out}")

# ════════════════════════════════════════════════════════════════════════════
# Chart 3 — Output File Size (MB)
# ════════════════════════════════════════════════════════════════════════════
df["output_mb"] = df["output_kb"] / 1024
fig, ax = plt.subplots(figsize=(10, 5.5))
grouped_bar(ax, "output_mb", "Output Size (MB)",
            "Output File Size by Encoder & Resolution", fmt="{:.1f}")
ax.set_xlabel("Resolution", fontsize=10)
fig.tight_layout()
out = os.path.join(OUT_DIR, "03_output_size.png")
fig.savefig(out, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {out}")

# ════════════════════════════════════════════════════════════════════════════
# Chart 4 — GPU Utilization % (NVENC only)
# ════════════════════════════════════════════════════════════════════════════
nvenc_df   = df[df["encoder"].str.startswith("NVENC")].copy()
nvenc_encs = nvenc_df["encoder"].unique().tolist()
x2     = np.arange(len(resolutions))
n2     = len(nvenc_encs)
off2   = np.linspace(-(n2 - 1) / 2, (n2 - 1) / 2, n2) * 0.28

fig, ax = plt.subplots(figsize=(8, 5))
for i, enc in enumerate(nvenc_encs):
    sub  = nvenc_df[nvenc_df["encoder"] == enc].set_index("resolution").reindex(resolutions)
    vals = sub["gpu_util_pct"].values
    bars = ax.bar(x2 + off2[i], vals, 0.28,
                  label=enc, color=ENCODER_COLORS.get(enc, "#888"),
                  edgecolor="white", linewidth=0.6, zorder=3)
    for bar, v in zip(bars, vals):
        if np.isfinite(v) and v > 0:
            ax.text(bar.get_x() + bar.get_width() / 2,
                    bar.get_height() + 0.5, f"{v:.1f}%",
                    ha="center", va="bottom", fontsize=8)
ax.set_xticks(x2)
ax.set_xticklabels(resolutions, fontsize=11)
ax.set_ylabel("GPU Utilization (%)", fontsize=10)
ax.set_xlabel("Resolution", fontsize=10)
ax.set_ylim(0, 50)
ax.set_title("NVENC GPU Utilization by Resolution", fontsize=12, fontweight="bold", pad=10)
ax.legend(fontsize=9, framealpha=0.7)
fig.tight_layout()
out = os.path.join(OUT_DIR, "04_gpu_utilization.png")
fig.savefig(out, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {out}")

# ════════════════════════════════════════════════════════════════════════════
# Chart 5 — NVENC vs CPU speedup ratio (FPS) per resolution
# ════════════════════════════════════════════════════════════════════════════
pivot  = df.pivot_table(index="resolution", columns="encoder", values="fps")
pivot  = pivot.reindex(RESOLUTION_ORDER)

speedup = pd.DataFrame({
    "NVENC-H264 / CPU-x264": pivot["NVENC-H264"] / pivot["CPU-x264"],
    "NVENC-H265 / CPU-x265": pivot["NVENC-H265"] / pivot["CPU-x265"],
})

fig, ax = plt.subplots(figsize=(8, 5))
bar_w = 0.30
xp = np.arange(len(RESOLUTION_ORDER))
for i, col in enumerate(speedup.columns):
    color = "#3DBE6C" if "H264" in col else "#E85C5C"
    bars = ax.bar(xp + (i - 0.5) * bar_w, speedup[col].values, bar_w,
                  label=col, color=color, edgecolor="white", linewidth=0.6, zorder=3)
    for bar, v in zip(bars, speedup[col].values):
        ax.text(bar.get_x() + bar.get_width() / 2,
                bar.get_height() + 0.01, f"{v:.2f}×",
                ha="center", va="bottom", fontsize=9, fontweight="bold")
ax.axhline(1.0, color="gray", linewidth=1.2, linestyle="--", label="1× (parity)")
ax.set_xticks(xp)
ax.set_xticklabels(RESOLUTION_ORDER, fontsize=11)
ax.set_ylabel("Speedup (×)", fontsize=10)
ax.set_xlabel("Resolution", fontsize=10)
ax.set_title("NVENC Speedup Over CPU Encoder (FPS Ratio)", fontsize=12, fontweight="bold", pad=10)
ax.legend(fontsize=9, framealpha=0.7)
fig.tight_layout()
out = os.path.join(OUT_DIR, "05_nvenc_speedup.png")
fig.savefig(out, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {out}")

# ════════════════════════════════════════════════════════════════════════════
# Chart 6 — PSNR comparison across all encoders & resolutions
# ════════════════════════════════════════════════════════════════════════════
fig, ax = plt.subplots(figsize=(10, 5.5))
grouped_bar(ax, "psnr", "PSNR (dB)",
            "Quality Comparison — Average PSNR by Encoder & Resolution",
            fmt="{:.2f}")
ax.set_xlabel("Resolution", fontsize=10)
# Higher is better annotation
ax.annotate("Higher is better ↑", xy=(0.98, 0.97), xycoords="axes fraction",
            ha="right", va="top", fontsize=9, color="gray", style="italic")
fig.tight_layout()
out = os.path.join(OUT_DIR, "06_psnr_comparison.png")
fig.savefig(out, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {out}")

# ════════════════════════════════════════════════════════════════════════════
# Chart 7 — Summary dashboard (2×3 grid)
# ════════════════════════════════════════════════════════════════════════════
fig, axes = plt.subplots(1, 3, figsize=(16, 5.5))
fig.suptitle("GPU-Accelerated Encoding Benchmark — RTX 3060 vs CPU (300 frames)",
             fontsize=13, fontweight="bold", y=1.01)

for ax, res in zip(axes, RESOLUTION_ORDER):
    sub = df[df["resolution"] == res].set_index("encoder").reindex(encoders)
    colors = [ENCODER_COLORS.get(e, "#888") for e in encoders]
    bars = ax.bar(encoders, sub["fps"].values, color=colors,
                  edgecolor="white", linewidth=0.6, zorder=3)
    for bar, v in zip(bars, sub["fps"].values):
        ax.text(bar.get_x() + bar.get_width() / 2,
                bar.get_height() + 5, f"{v:.0f}",
                ha="center", va="bottom", fontsize=8.5, fontweight="bold")
    ax.set_title(res.upper(), fontsize=12, fontweight="bold")
    ax.set_ylabel("FPS" if res == "720p" else "")
    ax.set_xticks(range(len(encoders)))
    ax.set_xticklabels(encoders, rotation=20, ha="right", fontsize=8.5)
    ax.yaxis.set_major_formatter(ticker.FuncFormatter(lambda v, _: f"{v:,.0f}"))

fig.tight_layout()
out = os.path.join(OUT_DIR, "07_dashboard.png")
fig.savefig(out, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {out}")

print(f"\nAll charts saved to: {OUT_DIR}/")
