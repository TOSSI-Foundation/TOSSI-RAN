<!--
SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
SPDX-License-Identifier: BSD-3-Clause-Open-MPI
-->

# TOSSI RAN

<img src="docs/tossi-logo.png" alt="TOSSI" width="120"/>

> **This repository is based on the OCUDU project.**
> TOSSI RAN is a fork of [OCUDU](https://ocudu.org), the open-source 5G O-RAN CU/DU software of the
> OCUDU Ecosystem Foundation, a Linux Foundation project. It starts from OCUDU's
> [`release_26_10`](https://gitlab.com/ocudu/ocudu/-/tree/release_26_10), and most of the code here is OCUDU's.
>
> - OCUDU project: <https://ocudu.org>
> - OCUDU source code: <https://gitlab.com/ocudu/ocudu>
> - OCUDU licence: BSD-3-Clause-Open-MPI, Copyright (C) 2021-2026 Software Radio Systems Limited (see [LICENSE](./LICENSE))
> - dApp runtime: OCUDU AI-RAN working group's [ocudu-dapp-platform](https://gitlab.com/ocudu/work_groups/wg2_ai_ran/ocudu-dapp-platform) (DeepSig Inc., BSD-3-Clause-Clear)
>
> OCUDU files keep their original copyright and licence notices. Files written by the TOSSI Foundation
> are marked as such and are under the Apache License 2.0; [NOTICE](NOTICE) lists every component and its licence.
> TOSSI RAN is not affiliated with or endorsed by the OCUDU project, the Linux Foundation or Software Radio Systems.

**TOSSI RAN** is a 5G O-RAN CU/DU stack based on **OCUDU**, and it interoperates with OpenAirInterface (OAI) components (an OAI L1 over nFAPI, the OAI RF simulator). This tree is its hardware-accelerated CU/DU stack. It exposes live metrics and control to an external NMS over a remote-control WebSocket (see [External NMS interface](#external-nms-interface)).

It adds three independent, opt-in hardware-acceleration paths:

- **Hardware-accelerated LDPC encoding and decoding on Intel ACC100 vRAN accelerator cards**, dispatched through the DPDK BBDEV API. The accelerator path replaces the AVX2/AVX-512 software kernels for the two heaviest channel-coding stages (PDSCH encode, PUSCH decode).
- **GPU-accelerated PRACH preamble detection on NVIDIA Ampere-class GPUs**, dispatched through a fused cuFFTDx kernel chain captured into a CUDA graph. The accelerator path replaces the AVX-512 FFTW software detector for the PRACH inner loop (correlation, IDFT, power accumulation, peak detection).
- **Inline-GPU uplink-PHY data path for PRACH detection and SRS channel estimation**, where the NIC DMA-writes fronthaul packets directly into GPU VRAM via NVIDIA GPUDirect RDMA and the CPU never sees the IQ payload. See [`docs/DEPLOYMENT_GPU_INLINE.md`](docs/DEPLOYMENT_GPU_INLINE.md) for the full guide.

Everything else in the upper-PHY chain stays on the CPU in all three cases, and the paths can be built and enabled independently. The fork preserves full upstream OCUDU functionality - the same L1/2/3 stack, the same 3GPP and O-RAN Alliance compliance - and adds:

- **LDPC offload for PDSCH and PUSCH** via DPDK BBDEV → ACC100 silicon
- **PRACH detection offload** via cuFFTDx fused kernel + CUDA graph → NVIDIA GPU silicon
- **Inline-GPU PRACH + SRS** via NIC GPUDirect-RDMA → GPU VRAM, bypassing the CPU entirely for the IQ payload
- **Unified PHY metrics** instrumenting both software and HW paths with identical fields (direct A/B comparison from one log format)
- **Multi-VF scaling** out of the box for ACC100; allowlist additional VFs and load spreads automatically
- **Zero-allocation hot path** on the GPU PRACH path - all device + pinned-host buffers pre-allocated at construction; `detect()` is a single `cudaGraphLaunch + cudaStreamSynchronize`
- **Configuration-driven activation** - flip ACC100 on/off via DU YAML, the GPU PRACH backend via the `OCUDU_PRACH_DFT_BACKEND` env var, and the inline-GPU path via per-cell `prach_rx_to_gpu` / `srs_rx_to_gpu` YAML flags; no code changes required for any of them

---

## Measured impact (real-traffic A/B)

### ACC100 LDPC

Single-cell n78 100 MHz TDD, 4T4R, real UE + iperf3 + video + speed tests. **Same UE, same RU; only the gNB binary differs.** Mean values over ~175 one-second windows:

| Metric | AVX-512 software | ACC100 hardware | Δ |
|---|---|---|---|
| LDPC Decoder avg latency | 51.6 µs | 24.5 µs | **−53 % (2.1× faster)** |
| LDPC Decoder tail latency (max) | 145.9 µs | 40.5 µs | **−72 % (3.6× tighter)** |
| LDPC Decoder throughput | 46.6 Mbps | 137.4 Mbps | **+195 % (2.9×)** |
| PDSCH Processor proc rate | 198.0 Mbps | 310.1 Mbps | **+57 %** |
| PUSCH Processor proc rate | 24.0 Mbps | 37.4 Mbps | **+56 %** |
| **Upper-PHY UL CPU usage** | **3.79 %** | **2.36 %** | **−38 %** |

The uplink CPU reduction is the headline operational benefit: roughly **one core freed** under sustained traffic, available for higher cell counts on the same host or tighter scheduling-latency budgets.

### GPU PRACH

Single-cell short-format PRACH (B4), seq=64, ports×sym=1, DFT=256. Live gNB with real over-the-air UEs. **Same host, same RU; only the env var differs.** Mean / max over rolling 1000-detect windows in steady state:

| Metric | CPU FFTW | GPU cuFFTDx | Δ |
|---|---|---|---|
| **Split 8 / X410 1T1R** mean latency | 112 µs | 78 µs | **−30 %** |
| Split 8 / X410 1T1R tail latency (max) | 161 µs | 107 µs | **−33 %** |
| **Split 7.2 / Liteon 4T4R** mean latency | 115 µs | 74 µs | **−36 %** |
| Split 7.2 / Liteon 4T4R tail latency (max) | 187 µs | 87 µs | **−55 % (2.1× tighter)** |
| Cold-start CUDA graph build (one-time, pre-UE-attach) | — | 3.5–5 ms | one per config key |

The tail-latency compression is the headline operational benefit: on Liteon 4T4R the worst-case PRACH detect drops by more than half, leaving margin in the slot deadline for everything downstream of the detector.

---

## Architecture at a glance

### ACC100 LDPC

```
┌────────────────────────────────────────────────────────────────────┐
│ DU-LOW · Upper PHY                                                 │
│                                                                    │
│  PDSCH:  TB → segment → ★ LDPC ENC ★ → rate-match → … → OFH TX     │
│  PUSCH:  OFH RX → demod → rate-dematch → ★ LDPC DEC ★ → CRC → MAC  │
│                              │                                     │
└──────────────────────────────┼─────────────────────────────────────┘
                               ▼
                  ┌─────────────────────────┐
                  │  HWACC metric decorator │   (unified metrics tap)
                  ├─────────────────────────┤
                  │  pdsch_enc_bbdev_impl   │
                  │  pusch_dec_bbdev_impl   │   (HARQ context, batching)
                  ├─────────────────────────┤
                  │  DPDK BBDEV device      │   (mbuf + op pools)
                  ├─────────────────────────┤
                  │  ACC100 silicon         │   (LDPC enc + dec + HARQ)
                  └─────────────────────────┘
                            via PCIe / VFIO
```

LDPC encode and LDPC decode are the only stages that move off-CPU; the upper-PHY factory selects HW or software once at startup based on the YAML.

### GPU PRACH

```
┌────────────────────────────────────────────────────────────────────┐
│ DU-LOW · Upper PHY                                                 │
│                                                                    │
│  PRACH:  OFH RX → OFDM demod → PRACH buffer → ★ PRACH DETECT ★ → MAC│
│                                                       │            │
└───────────────────────────────────────────────────────┼────────────┘
                                                       ▼
                                  ┌─────────────────────────────────┐
                                  │  prach_detector_gpu_impl        │
                                  │  (CPU prologue: RSSI, ZC cache, │
                                  │   stage cbf16, graph lookup)    │
                                  ├─────────────────────────────────┤
                                  │  CUDA Graph Exec (cached)       │
                                  │   H2D → cbf16→cf32 → cuFFTDx    │
                                  │   → combine → per-shift accum   │
                                  │   → argmax+divide → D2H         │
                                  ├─────────────────────────────────┤
                                  │  cuFFT / cuFFTDx / CUDA runtime │
                                  ├─────────────────────────────────┤
                                  │  NVIDIA GPU (RTX A4000 / 8000)  │
                                  └─────────────────────────────────┘
                                            via PCIe / pinned host
```

PRACH detect is the only stage that moves off-CPU; the upper-PHY factory selects GPU or CPU once at startup based on the `OCUDU_PRACH_DFT_BACKEND` environment variable.

---

## Documentation

| Document | Contents |
|---|---|
| **[`docs/DEPLOYMENT.md`](docs/DEPLOYMENT.md)** | Full ACC100 LDPC deployment guide: prerequisites, kernel/VFIO setup, DPDK and pf_bb_config install, build flags, YAML configuration, startup verification, metrics, troubleshooting |
| **[`docs/DEPLOYMENT_GPU_PRACH.md`](docs/DEPLOYMENT_GPU_PRACH.md)** | Full GPU PRACH deployment guide: prerequisites, NVIDIA driver / CUDA / MathDx install, GPU persistence and clock-lock setup, build flags, env-var configuration, startup verification, kernel-chain reference, metrics, results, troubleshooting |
| **[`docs/DEPLOYMENT_GPU_INLINE.md`](docs/DEPLOYMENT_GPU_INLINE.md)** | Full inline-GPU PRACH + SRS deployment guide: GPUDirect-RDMA setup, topologies, build flags, YAML configuration, quick start, runtime environment variables, performance results |
| [`docs/XN_HANDOVER.md`](docs/XN_HANDOVER.md) | Xn handover setup, the two example gNB configs, manual and A3-triggered handover, and O1 measurement KPIs. |
| [`docs/FAPI_SPLIT.md`](docs/FAPI_SPLIT.md) · [`docs/fapi_split_topologies.md`](docs/fapi_split_topologies.md) | FAPI L1/L2 split: topologies, quick start, configuration, OAI L1 interop. |
| [`docs/NETWORK_SLICING.md`](docs/NETWORK_SLICING.md) | Network slicing: per-slice RRM, admission control, slice-aware mobility, O1 metrics, configuration. |
| [`ml/ML_MCS.md`](ml/ML_MCS.md) | ML-based UL link adaptation: inference, dataset logging, online training, configuration. |

---

## Quick start (ACC100 path)

Prerequisites in one line: Intel ACC100 with at least one VF, DPDK ≥ 22.11, `pf_bb_config` ≥ 24.03, IOMMU on, hugepages allocated. Full prerequisite + setup procedure in [`docs/DEPLOYMENT.md`](docs/DEPLOYMENT.md).

```bash
# Build
mkdir -p build_hwacc && cd build_hwacc
sudo cmake -DDU_SPLIT_TYPE=SPLIT_7_2 \
           -DENABLE_DPDK=True \
           -DENABLE_PDSCH_HWACC=True \
           -DENABLE_PUSCH_HWACC=True \
           -DASSERT_LEVEL=MINIMAL \
           ../
sudo make -j$(nproc)

# Run
sudo ./apps/gnb/gnb -c /path/to/gnb_acc100.yaml
```

Look for these lines in the log to confirm the accelerator is in use:

```
[HWACC] [I] [bbdev] dev=0 driver=intel_acc100_vf ...
[HWACC] [I] [bbdev] dev=0 started: ldpc_enc_q=N ldpc_dec_q=N ...
```

## Quick start (GPU PRACH path)

Prerequisites in one line: NVIDIA Ampere GPU (SM86+), CUDA Toolkit ≥ 12.0, NVIDIA MathDx 26.03 at `/opt/nvidia-mathdx-26.03.0-cuda13/`, NVIDIA driver ≥ 525. Full prerequisite + setup procedure in [`docs/DEPLOYMENT_GPU_PRACH.md`](docs/DEPLOYMENT_GPU_PRACH.md).

```bash
# Build
mkdir -p build_gpu_split7_2 && cd build_gpu_split7_2
cmake -DDU_SPLIT_TYPE=SPLIT_7_2 \
      -DENABLE_DFT_GPU=ON \
      -DENABLE_DPDK=True \
      -DASSERT_LEVEL=MINIMAL \
      ../
make -j$(nproc)

# Run with GPU PRACH detector
OCUDU_PRACH_DFT_BACKEND=gpu_full \
  ./apps/gnb/gnb -c /path/to/gnb_split7_2.yaml
```

Look for these lines in the log to confirm the GPU detector is in use:

```
PRACH DFT backend: gpu_full (CUDA-shell detector)
[prach_detector_gpu] constructed: idft_long=1024 idft_short=256 max_batch=768 ...
[prach_detector_gpu] graph cache miss #1: long=false seq=64 ports*sym=1 dft=256 ... build=4953us
[prach_detector_gpu] stats: detects=1000 graph_builds=1 cached_graphs=1 mean=78us min=70us max=107us
```

The CPU fallback detector's stats line should show `detects=0` throughout the run, confirming all PRACH windows are routed to the GPU path.

---

## Xn handover

Two OCUDU gNBs on the same 5G core, joined by an **Xn** interface, so a UE is handed over directly between them (RAN-to-RAN signalling over Xn, then an NGAP Path Switch to the AMF to repoint the downlink). A working intra-frequency two-gNB pair ships in `configs/` ([`..._xnap_gnb1.yml`](configs/gnb_ru_liteon_tdd_n78_100mhz_xnap_gnb1.yml), [`..._xnap_gnb2.yml`](configs/gnb_ru_liteon_tdd_n78_100mhz_xnap_gnb2.yml)). Handovers trigger two ways:

| Trigger | How |
|---|---|
| **gNB-triggered (manual)** | `ho <serving_pci> <rnti> <target_pci> <target_plmn> <target_tac>` on the serving gNB console |
| **A3 event-triggered (automatic)** | set `cu_cp.mobility.trigger_handover_from_measurements: true`; the UE's A3 measurement report drives the HO |

The same serving/neighbour measurements (RSRP/RSRQ/SINR) are also exported as `cu-cp.meas_reports` KPIs over O1. Full setup and config reference: [`docs/XN_HANDOVER.md`](docs/XN_HANDOVER.md).

---

## FAPI L1/L2 split

An **in-process FAPI split between L2 (MAC) and L1 (PHY)**, with messages flowing through an **xSM (DPDK-backed shared-memory) transport** and an **XFAPI translator-bridge** sitting between the two processes. `odu_high` (L2/MAC) and `odu_low` (L1/PHY) can run as separate processes, optionally on separate hosts, while remaining wire-compatible with the upstream OCUDU FAPI implementation; the same `odu_high` can also drive an **OAI L1** over the bridge via nFAPI. Full setup, topologies, and configuration: [`docs/FAPI_SPLIT.md`](docs/FAPI_SPLIT.md) and [`docs/fapi_split_topologies.md`](docs/fapi_split_topologies.md).

---

## Network slicing

End-to-end 5G network slicing across the DU scheduler, DU/CU admission, and CU-CP mobility. A slice is one **S-NSSAI** (`SST` + optional `SD`); per-slice PRB tiers follow **TS 28.541 RRMPolicyRatio**, the DU and CU-CP both enforce slice admission, handovers are vetoed or re-ranked when the target cell can't serve the UE's active slices, and per-slice metrics are exported over O1. Full details and configuration: [`docs/NETWORK_SLICING.md`](docs/NETWORK_SLICING.md).

---

## ML-based UL link adaptation

Machine-learning uplink MCS selection for the scheduler. A gradient-boosted model predicts `P(crc_success | channel state, candidate MCS)`; at decision time the scheduler sweeps candidate MCS and picks the highest whose predicted success meets the configured BLER target, falling back to OLLA otherwise. Inference, dataset logging and online retraining are all gated by the `ml_mcs` YAML block and disabled by default. Full details: [`ml/ML_MCS.md`](ml/ML_MCS.md).

---

## External NMS interface

Every gNB, CU and DU binary in this tree can be managed by an external NMS through the remote-control WebSocket. Enable it in the config; keep it on loopback (or behind an authenticated proxy), since the port itself is unauthenticated:

```yaml
remote_control:
  enabled: true
  bind_addr: 127.0.0.1
  port: 8001            # 8002 for the CU of a split (configs/cu.yml), so both can run on one host
metrics:
  enable_json: true     # JSON metrics pushed to every subscriber
  layers:               # per-layer telemetry, each opt-in
    enable_sched_ue: true
    enable_rlc: true
    enable_du_low: true # PHY
    enable_pdcp: true   # CU
    enable_rrc: true    # CU: RRC, mobility, UE measurement reports
    enable_ngap: true   # CU
  periodicity:
    du_report_period: 1000
```

Send `{"cmd": "metrics_subscribe"}` to receive the JSON metrics stream (`cells` with `cell_metrics`, `ue_list` and `event_list`; `rlc_metrics`; `du_low`; `cu-cp`; `cu-up`; `ru`); `metrics_unsubscribe` stops it. Every other command is a JSON object with `cmd` and its arguments, answered with one JSON reply:

| Area | Commands |
|---|---|
| Cell administration (CU-CP) | `cell_status`, `cell_lock`, `cell_unlock`, `cell_bar`, `cell_unbar`, `sib_update` |
| Mobility (CU-CP) | `trigger_handover`, `trigger_conditional_handover`, `mobility_report_config_set` / `_remove`, `mobility_periodic_report_set`, `mobility_neighbor_add` / `_remove`, `mobility_cell_set` / `_remove` |
| UE (CU-CP, DU) | `ue_release` (to RRC_IDLE, optional redirect), `ue_sched_config_set` (per-UE PRB floor / cap and max HARQ retransmissions) |
| Slicing (DU) | `rrm_policy_ratio_set` (per-slice min / max / dedicated PRB share) |
| Link adaptation (DU) | `agent_policy_set` (in-DU link-adaptation policy: off / shadow / active, MCS bounds, BLER targets, red line; the scheduler's `cell_metrics.la_policy` reports its version, mode and reverts) |
| Radio (DU, RU) | `ssb_set`, `ru_gain_set`, `ru_tx_time_offset_set` (SDR radios; Open Fronthaul RUs are configured over M-plane), `ntn_config_update` |

---

## Repository layout

| Path | Contents |
|---|---|
| [`apps/`](apps/) | Application units (gNB, DU, CU, split-7.2 / split-8 helpers) |
| [`lib/hal/dpdk/`](lib/hal/dpdk/) | DPDK EAL, mbuf pools, **BBDEV device wrappers** (`bbdev_acc.cpp`, op pool factory) |
| [`lib/hal/cuda/`](lib/hal/cuda/) | CUDA HAL: **`prach_detector_gpu_kernel.cu`** (six per-stage kernels) and **`prach_detector_gpudx_kernel.cu`** (cuFFTDx fused kernel for sizes 128–4096) for the GPU PRACH path, plus the **inline-GPU pipelines + kernels** (`inline_prach_pipeline.cpp`, `inline_srs_pipeline.cpp`, `*_inline_kernels.cu`, `*_inline_bfp_kernel.cu`, `vram_prach_buffer.cpp`, `vram_srs_buffer.cpp`, `gpu_dpdk_mempool.cpp`) |
| [`lib/phy/upper/channel_processors/`](lib/phy/upper/channel_processors/) | Upper-PHY processors; **HW LDPC encode/decode BBDEV impls** live here |
| [`lib/phy/upper/channel_processors/prach/`](lib/phy/upper/channel_processors/prach/) | PRACH detector implementations; **`prach_detector_gpu_impl.cpp`** drives the CUDA graph pipeline and CPU bookends |
| [`lib/phy/metrics/`](lib/phy/metrics/) | PHY metrics, including the **HWACC decorator** layer and the unified GPU/CPU PRACH detector stats |
| [`lib/du/du_low/`](lib/du/du_low/) | DU-low (PHY) factory and runtime; reads `OCUDU_PRACH_DFT_BACKEND` to choose the PRACH detector |
| [`lib/du/du_high/`](lib/du/du_high/) | DU-high (MAC, RLC, scheduler) |
| [`lib/ipc/xsm/`](lib/ipc/xsm/) · [`lib/fapi/serialization/`](lib/fapi/serialization/) | xSM shared-memory transport and FAPI P5/P7 serialization for the FAPI L1/L2 split |
| [`lib/scheduler/slicing/`](lib/scheduler/slicing/) | Per-slice PRB allocation (`inter_slice_scheduler`) for network slicing |
| [`lib/scheduler/support/`](lib/scheduler/support/) | ML MCS predictor and exported model |
| [`ml/`](ml/) | ML training, serving (online retrain), and analysis framework |
| [`lib/cu_cp/`](lib/cu_cp/) · [`lib/cu_up/`](lib/cu_up/) | CU control plane and user plane |
| [`docs/`](docs/) | Project documentation (this fork's deployment + integration guides) |

---

## License

OCUDU code: BSD 3-Clause Open MPI variant, Copyright (C) 2021-2026 Software Radio Systems Limited - see the [LICENSE](./LICENSE) file.
Files written by the TOSSI Foundation: Apache License 2.0, Copyright 2026 TOSSI Foundation - see [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt).
Each file says which applies; [NOTICE](NOTICE) lists the other components and their licences.
Portions of this software may implement 3GPP specifications, which may be subject to additional licensing requirements.
