#!/usr/bin/env python3
"""
Generate architecture diagrams for the report (Section 3).
Saves PNGs to results/diagrams/
"""

import os
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.patches as mpatches
from matplotlib.patches import FancyArrowPatch, FancyBboxPatch
import matplotlib.patheffects as pe
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT  = os.path.join(ROOT, "results", "diagrams")
os.makedirs(OUT, exist_ok=True)

plt.rcParams.update({
    "font.family": "DejaVu Sans",
    "figure.dpi": 150,
    "axes.spines.top":    False,
    "axes.spines.right":  False,
    "axes.spines.left":   False,
    "axes.spines.bottom": False,
})

def box(ax, x, y, w, h, label, sublabel=None,
        fc="#4C9BE8", ec="#2a6fa8", tc="white", fontsize=10, radius=0.04):
    fancy = FancyBboxPatch((x - w/2, y - h/2), w, h,
                            boxstyle=f"round,pad=0.01,rounding_size={radius}",
                            fc=fc, ec=ec, lw=1.5, zorder=3)
    ax.add_patch(fancy)
    if sublabel:
        ax.text(x, y + h*0.12, label,   ha="center", va="center",
                fontsize=fontsize, fontweight="bold", color=tc, zorder=4)
        ax.text(x, y - h*0.22, sublabel, ha="center", va="center",
                fontsize=fontsize - 2, color=tc, alpha=0.85, zorder=4)
    else:
        ax.text(x, y, label, ha="center", va="center",
                fontsize=fontsize, fontweight="bold", color=tc, zorder=4)

def arrow(ax, x0, y0, x1, y1, label=None, color="#555", lw=1.8):
    ax.annotate("", xy=(x1, y1), xytext=(x0, y0),
                arrowprops=dict(arrowstyle="-|>", color=color,
                                lw=lw, mutation_scale=16), zorder=2)
    if label:
        mx, my = (x0+x1)/2, (y0+y1)/2
        ax.text(mx + 0.02, my, label, fontsize=7.5, color="#444",
                ha="left", va="center", zorder=5)

# ══════════════════════════════════════════════════════════════════════════════
# Diagram 1 — Overall System Architecture
# ══════════════════════════════════════════════════════════════════════════════
fig, ax = plt.subplots(figsize=(13, 6))
ax.set_xlim(0, 13); ax.set_ylim(0, 6)
ax.set_aspect("equal"); ax.axis("off")
ax.set_title("Figure 1 — Overall System Architecture", fontsize=13,
             fontweight="bold", pad=12)

# Input
box(ax, 1.2, 3.0, 1.8, 0.8, "Raw YUV File", "YUV 4:2:0\n(720p/1080p/4K)",
    fc="#607D8B", ec="#37474F", fontsize=8.5)

# main.cpp driver
box(ax, 4.0, 3.0, 2.0, 2.6, "main.cpp", "Benchmark Runner\n& CSV Writer",
    fc="#5C6BC0", ec="#3949AB", fontsize=9)

# four encoders
ENC = [
    (7.2, 5.0, "CPU-x264",    "libx264",             "#4C9BE8", "#2a6fa8"),
    (7.2, 3.7, "CPU-x265",    "libx265",             "#4C9BE8", "#2a6fa8"),
    (7.2, 2.3, "NVENC-H264",  "NVENC API",           "#3DBE6C", "#1e8a45"),
    (7.2, 1.0, "NVENC-H265",  "NVENC API",           "#3DBE6C", "#1e8a45"),
]
for ex, ey, el, esl, efc, eec in ENC:
    box(ax, ex, ey, 1.9, 0.75, el, esl, fc=efc, ec=eec, fontsize=8.5)
    arrow(ax, 3.0, 3.0, 6.25, ey)

# Encoded output
box(ax, 9.5, 3.0, 1.7, 0.8, "Bitstream", ".h264 / .h265\non disk",
    fc="#607D8B", ec="#37474F", fontsize=8.5)
for _, ey, *_ in ENC:
    arrow(ax, 8.15, ey, 8.6, 3.0)

# PSNR
box(ax, 9.5, 1.5, 1.7, 0.7, "PSNR", "ffmpeg lavfi\npsnr filter",
    fc="#F4A535", ec="#b57a20", fontsize=8.5)
arrow(ax, 9.5, 2.6, 9.5, 1.85)
arrow(ax, 1.2, 2.6, 1.2, 0.5)
ax.annotate("", xy=(8.6, 1.5), xytext=(1.2, 0.5),
            arrowprops=dict(arrowstyle="-|>", color="#555", lw=1.8,
                            connectionstyle="arc3,rad=-0.2"), zorder=2)
ax.text(5.0, 0.25, "source YUV (for comparison)", fontsize=7.5,
        color="#555", ha="center")

# CSV
box(ax, 11.8, 3.0, 1.7, 0.8, "benchmark.csv", "FPS · time · size\nGPU% · PSNR",
    fc="#E85C5C", ec="#a33030", fontsize=8.5)
arrow(ax, 10.35, 3.0, 10.95, 3.0)
arrow(ax, 10.35, 1.5, 11.8, 2.6)

# NVML annotation
ax.text(6.7, 0.25, "NVML thread polls GPU util% during NVENC runs",
        fontsize=7.5, color="#1e8a45", ha="center",
        style="italic")

fig.tight_layout()
p = os.path.join(OUT, "fig1_architecture.png")
fig.savefig(p, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {p}")


# ══════════════════════════════════════════════════════════════════════════════
# Diagram 2 — x264 Lookahead & Flush Problem
# ══════════════════════════════════════════════════════════════════════════════
fig, axes = plt.subplots(1, 2, figsize=(13, 5.5))
fig.suptitle("Figure 2 — x264 Lookahead Buffering & Flush Behaviour",
             fontsize=13, fontweight="bold")

FRAMES = 10
colors_in  = "#4C9BE8"
colors_buf = "#F4A535"
colors_out = "#3DBE6C"
colors_err = "#E85C5C"

for col, (ax, title, flush_correct) in enumerate(zip(
        axes,
        ["(a) Broken flush:  do { } while (bytes > 0)",
         "(b) Fixed flush:   while (delayed_frames > 0)"],
        [False, True])):

    ax.set_xlim(-0.5, FRAMES + 0.5)
    ax.set_ylim(-1.2, 4.5)
    ax.axis("off")
    ax.set_title(title, fontsize=10, fontweight="bold", pad=8,
                 color=colors_err if not flush_correct else "#2a6fa8")

    # Row labels
    for ry, rl in [(3.7, "Submitted\nframes"),
                   (2.2, "x264 lookahead\nbuffer"),
                   (0.7, "Output\nbytes")]:
        ax.text(-0.4, ry, rl, ha="right", va="center", fontsize=8, color="#444")

    # Draw submitted frames
    for i in range(FRAMES):
        fc = FancyBboxPatch((i + 0.1, 3.35), 0.8, 0.7,
                            boxstyle="round,pad=0.02",
                            fc=colors_in, ec="white", lw=1, zorder=3)
        ax.add_patch(fc)
        ax.text(i + 0.5, 3.7, f"F{i}", ha="center", va="center",
                fontsize=7, color="white", fontweight="bold", zorder=4)

    # Lookahead buffer — all 10 frames buffered
    buf = FancyBboxPatch((0.05, 1.85), FRAMES - 0.1, 0.7,
                         boxstyle="round,pad=0.02",
                         fc=colors_buf, ec="#b57a20", lw=1.5, zorder=3)
    ax.add_patch(buf)
    ax.text(FRAMES/2, 2.2, "All 10 frames buffered (lookahead)",
            ha="center", va="center", fontsize=8.5,
            color="white", fontweight="bold", zorder=4)

    arrow(ax, FRAMES/2, 3.35, FRAMES/2, 2.55, color="#555")

    if not flush_correct:
        # Broken: flush returns 0, exits immediately, output = 0
        ax.text(FRAMES/2, 0.7,
                "flush( nullptr ) → bytes = 0\n→ while(bytes>0) exits immediately\n→ 0 bytes written ✗",
                ha="center", va="center", fontsize=8.5,
                color=colors_err, fontweight="bold",
                bbox=dict(fc="#fff0f0", ec=colors_err, lw=1.5, boxstyle="round,pad=0.3"))
    else:
        # Fixed: drain all delayed frames
        for i in range(FRAMES):
            fc2 = FancyBboxPatch((i + 0.1, 0.35), 0.8, 0.7,
                                 boxstyle="round,pad=0.02",
                                 fc=colors_out, ec="white", lw=1, zorder=3)
            ax.add_patch(fc2)
            ax.text(i + 0.5, 0.7, f"F{i}", ha="center", va="center",
                    fontsize=7, color="white", fontweight="bold", zorder=4)
        arrow(ax, FRAMES/2, 1.85, FRAMES/2, 1.05, color="#555")
        ax.text(FRAMES/2, -0.7,
                "while( delayed_frames() > 0 )\n→ drains all 10 frames ✓",
                ha="center", va="center", fontsize=8.5,
                color="#1a6b35", fontweight="bold",
                bbox=dict(fc="#f0fff4", ec=colors_out, lw=1.5, boxstyle="round,pad=0.3"))

fig.tight_layout()
p = os.path.join(OUT, "fig2_x264_lookahead.png")
fig.savefig(p, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {p}")


# ══════════════════════════════════════════════════════════════════════════════
# Diagram 3 — NVENC Double-Buffer Pipeline
# ══════════════════════════════════════════════════════════════════════════════
fig, ax = plt.subplots(figsize=(13, 6.5))
ax.set_xlim(-0.5, 13.5); ax.set_ylim(-0.5, 7)
ax.axis("off")
ax.set_title("Figure 3 — NVENC Double-Buffer Pipeline (PIPELINE_DEPTH = 2)",
             fontsize=13, fontweight="bold", pad=12)

SLOT_FC   = ["#4C9BE8", "#F4A535"]   # slot A=blue, slot B=amber
SLOT_EC   = ["#2a6fa8", "#b57a20"]
GPU_FC    = "#3DBE6C"
DRAIN_FC  = "#E85C5C"
ROW_CPU   = 5.2
ROW_GPU   = 3.2
ROW_OUT   = 1.2

steps = [
    # (frame, slot, label_cpu, gpu_busy_slot, drain_slot)
    (0, 0, "Fill slot A\n(Frame 0)", None,  None),
    (1, 0, "Submit slot A\n→ GPU",   0,     None),
    (2, 1, "Fill slot B\n(Frame 1)", 0,     None),
    (3, 1, "Submit slot B\n→ GPU",   1,     0),
    (4, 0, "Drain slot A\nFill slot A\n(Frame 2)", 1, 0),
    (5, 0, "Submit slot A\n→ GPU",   0,     1),
    (6, 1, "Drain slot B\nFill slot B\n(Frame 3)", 0, 1),
]

T_W = 1.7   # step width
T_H = 0.85  # box height
GAP = 0.15

for step_i, (frame, slot, cpu_lbl, gpu_slot, drain_slot) in enumerate(steps):
    tx = step_i * (T_W + GAP)

    # CPU action box
    scpu = SLOT_FC[slot]
    ecpu = SLOT_EC[slot]
    b = FancyBboxPatch((tx, ROW_CPU - T_H/2), T_W, T_H,
                       boxstyle="round,pad=0.03",
                       fc=scpu, ec=ecpu, lw=1.5, zorder=3)
    ax.add_patch(b)
    ax.text(tx + T_W/2, ROW_CPU, cpu_lbl, ha="center", va="center",
            fontsize=7.2, color="white", fontweight="bold", zorder=4)

    # GPU encoding bar
    if gpu_slot is not None:
        gfc = SLOT_FC[gpu_slot]
        gec = SLOT_EC[gpu_slot]
        bg = FancyBboxPatch((tx, ROW_GPU - T_H/2), T_W, T_H,
                            boxstyle="round,pad=0.03",
                            fc=gfc, ec=gec, lw=1.5, zorder=3, alpha=0.75)
        ax.add_patch(bg)
        lbl = ["Encoding\nslot A (H/W)", "Encoding\nslot B (H/W)"][gpu_slot]
        ax.text(tx + T_W/2, ROW_GPU, lbl, ha="center", va="center",
                fontsize=7.2, color="white", fontweight="bold", zorder=4)

    # Drain output
    if drain_slot is not None:
        bd = FancyBboxPatch((tx, ROW_OUT - T_H/2), T_W, T_H,
                            boxstyle="round,pad=0.03",
                            fc=DRAIN_FC, ec="#a33030", lw=1.5, zorder=3)
        ax.add_patch(bd)
        lbl = ["Bitstream out\n(slot A)", "Bitstream out\n(slot B)"][drain_slot]
        ax.text(tx + T_W/2, ROW_OUT, lbl, ha="center", va="center",
                fontsize=7.2, color="white", fontweight="bold", zorder=4)

    # Step number
    ax.text(tx + T_W/2, 6.6, f"t{step_i}", ha="center", va="center",
            fontsize=9, color="#555", fontweight="bold")

# Row labels
for ry, rl, rc in [
        (ROW_CPU, "CPU Thread", "#2a6fa8"),
        (ROW_GPU, "NVENC HW",   "#1e8a45"),
        (ROW_OUT, "Output",     "#a33030")]:
    ax.text(-0.4, ry, rl, ha="right", va="center", fontsize=9,
            color=rc, fontweight="bold")

# Horizontal dashed dividers
for ry in [ROW_CPU - 1.1, ROW_GPU - 1.1]:
    ax.axhline(ry, color="#ccc", lw=1.0, linestyle="--", zorder=1)

# Legend
legend_items = [
    mpatches.Patch(fc=SLOT_FC[0], ec=SLOT_EC[0], label="Slot A"),
    mpatches.Patch(fc=SLOT_FC[1], ec=SLOT_EC[1], label="Slot B"),
    mpatches.Patch(fc=DRAIN_FC,  ec="#a33030",   label="Bitstream drained"),
]
ax.legend(handles=legend_items, loc="lower right", fontsize=9, framealpha=0.7)

# Overlap annotation
ax.annotate("", xy=(2*(T_W+GAP) + T_W, ROW_GPU),
            xytext=(1*(T_W+GAP), ROW_GPU + 0.6),
            arrowprops=dict(arrowstyle="-|>", color="#1e8a45", lw=1.5))
ax.text(1*(T_W+GAP), ROW_GPU + 0.75,
        "CPU fills slot B\nwhile GPU encodes slot A\n→ no idle gaps",
        fontsize=7.5, color="#1e8a45", style="italic")

fig.tight_layout()
p = os.path.join(OUT, "fig3_nvenc_doublebuffer.png")
fig.savefig(p, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {p}")


# ══════════════════════════════════════════════════════════════════════════════
# Diagram 4 — NVML GPU Monitoring Thread
# ══════════════════════════════════════════════════════════════════════════════
fig, ax = plt.subplots(figsize=(12, 4.5))
ax.set_xlim(0, 12); ax.set_ylim(-0.5, 4.5)
ax.axis("off")
ax.set_title("Figure 4 — NVML GPU Utilization Monitoring (Parallel Thread)",
             fontsize=13, fontweight="bold", pad=12)

# Timeline bar
ax.barh(2.5, 10, left=1, height=0.5, color="#4C9BE8", alpha=0.3,
        edgecolor="#2a6fa8", linewidth=1.5)
ax.text(1, 2.5, "monitor.start()", ha="left", va="center",
        fontsize=8.5, color="#2a6fa8", fontweight="bold",
        bbox=dict(fc="white", ec="#2a6fa8", lw=1, boxstyle="round,pad=0.2"))
ax.text(11, 2.5, "monitor.stop()\n→ return avg%", ha="right", va="center",
        fontsize=8.5, color="#2a6fa8", fontweight="bold",
        bbox=dict(fc="white", ec="#2a6fa8", lw=1, boxstyle="round,pad=0.2"))
ax.text(6, 3.25, "Encode loop running (300 frames)", ha="center",
        fontsize=9, color="#2a6fa8", style="italic")

# Poll ticks
poll_times = np.arange(1.5, 11, 0.5)
util_vals  = np.clip(np.random.default_rng(42).normal(25, 5, len(poll_times)), 5, 45)
for px, pv in zip(poll_times, util_vals):
    ax.vlines(px, 2.75, 2.75 + pv/70, color="#3DBE6C", lw=2, zorder=4)
    ax.plot(px, 2.75 + pv/70, "o", color="#3DBE6C", ms=4, zorder=5)

ax.text(6.2, 1.5,
        "Poll thread: nvmlDeviceGetUtilizationRates() every 50 ms\n"
        "Accumulates samples → computes mean on stop()",
        ha="center", va="center", fontsize=8.5, color="#1e6b35",
        bbox=dict(fc="#f0fff4", ec="#3DBE6C", lw=1.2, boxstyle="round,pad=0.4"))

# Thread row label
ax.text(0.9, 3.6, "NVML\nThread", ha="center", va="center",
        fontsize=8, color="#444")
ax.text(0.9, 2.5, "Encode\nThread", ha="center", va="center",
        fontsize=8, color="#444")

# Encode thread bar
ax.barh(2.5, 10, left=1, height=0.0, color="none")

ax.annotate("50 ms interval", xy=(2.5, 2.75 + 0.35), xytext=(3.5, 4.1),
            fontsize=7.5, color="#555",
            arrowprops=dict(arrowstyle="-|>", color="#555", lw=1.2))

fig.tight_layout()
p = os.path.join(OUT, "fig4_nvml_monitoring.png")
fig.savefig(p, bbox_inches="tight")
plt.close(fig)
print(f"Saved: {p}")

print(f"\nAll diagrams saved to: {OUT}/")
