<!-- SPDX-FileCopyrightText: 2026 TOSSI Foundation -->
<!-- SPDX-License-Identifier: Apache-2.0 -->

<p align="center">
  <img src="docs/images/tossi_logo.webp" width="96" alt="TOSSI logo">
</p>

<h1 align="center">TOSSI RAN</h1>

<p align="center">
  The 5G radio access network of TOSSI: a gNB with CU and DU applications, hardware acceleration and a dApp runtime.
</p>

<p align="center">
  <a href="https://tossi.org/"><b>tossi.org</b></a>
  &nbsp;·&nbsp;
  <a href="https://tossi.org/docs/">Documentation</a>
  &nbsp;·&nbsp;
  <a href="#build-from-source">Build from source</a>
</p>

## Overview

TOSSI RAN is based on the OCUDU project (OCUDU Ecosystem Foundation, a Linux Foundation project), the open source
5G CU/DU software at [gitlab.com/ocudu/ocudu](https://gitlab.com/ocudu/ocudu). It starts from OCUDU release 26.10,
and most of the code in this repository is OCUDU code.

TOSSI RAN contains the full gNB stack (L1, L2 and L3). It runs as one gNB process or split into CU-CP, CU-UP and DU
processes, and connects to a 5G core over NG (for example TOSSI Core). The radio can be an SDR, an O-RAN split 7.2
radio unit, a ZeroMQ or RF simulator link, or an OpenAirInterface (OAI) L1 over FAPI.

This branch also contains the dApp runtime of the OCUDU AI-RAN working group
([ocudu-dapp-platform](https://gitlab.com/ocudu/work_groups/wg2_ai_ran/ocudu-dapp-platform)). A dApp is a program that
runs next to the gNB, receives data from the PHY and the scheduler, and can control them in real time over the E3
interface.

TOSSI RAN is not affiliated with or endorsed by the OCUDU project, the Linux Foundation or Software Radio Systems.

## What TOSSI adds

All additions are opt-in. When they are not enabled in the build or the configuration, the gNB behaves as OCUDU.

| Area | Description | Guide |
|---|---|---|
| ACC100 LDPC offload | PDSCH LDPC encoding and PUSCH LDPC decoding on Intel ACC100 cards through the DPDK BBDEV API. | [docs/DEPLOYMENT.md](docs/DEPLOYMENT.md) |
| GPU PRACH detection | PRACH preamble detection on an NVIDIA GPU with a cuFFTDx kernel chain in a CUDA graph. Selected with `OCUDU_PRACH_DFT_BACKEND=gpu_full`. | [docs/DEPLOYMENT_GPU_PRACH.md](docs/DEPLOYMENT_GPU_PRACH.md) |
| Inline GPU PRACH and SRS | The NIC writes fronthaul packets to GPU memory with GPUDirect RDMA, and PRACH detection and SRS channel estimation run on the GPU. Enabled per cell with `prach_rx_to_gpu` and `srs_rx_to_gpu`. | [docs/DEPLOYMENT_GPU_INLINE.md](docs/DEPLOYMENT_GPU_INLINE.md) |
| FAPI L1/L2 split | `odu_high` (MAC) and `odu_low` (PHY) run as separate processes. FAPI messages pass over the xSM shared memory transport and an xFAPI bridge, which can also drive an OAI L1 or an NVIDIA Aerial L1. | [docs/FAPI_SPLIT.md](docs/FAPI_SPLIT.md) |
| Xn handover | Handover between two gNBs over Xn, triggered manually or by A3 measurement reports, and from E2SM-RC control. | [docs/XN_HANDOVER.md](docs/XN_HANDOVER.md) |
| Network slicing | Per-slice PRB shares (RRMPolicyRatio, TS 28.541), slice admission in DU and CU-CP, slice-aware mobility and per-slice metrics. | [docs/NETWORK_SLICING.md](docs/NETWORK_SLICING.md) |
| ML in the scheduler | Uplink MCS selection, BSR periodicity prediction, CSI prediction and a hierarchical slice manager (Slice-ML), with training and online retraining in `ml/`. | [ml/ML_MCS.md](ml/ML_MCS.md), [ml/BSR_ML.md](ml/BSR_ML.md) |
| NTN | GEO and LEO satellite scenarios over ZeroMQ and the RF simulator: geometry-driven delay, satellite switch and handover, regenerative payload and inter-satellite link testbeds, and NRPPa positioning. | `configs/ntn/`, `scripts/` |
| RF simulator and Sionna | An OAI RF simulator radio driver with a multi-UE test harness, and a Sionna ray-traced channel driver. | `rfsim_multi_ue.sh`, `utils/sionna/` |
| Sensing | Monostatic sensing in the gNB process. The lower PHY copies TX and RX baseband into a ring, and a sensing library from TOSSI SenF reports to the SenF over Ns. | `sensing` section of the gNB configuration |
| NMS interface | Every gNB, CU and DU binary can be managed by an external NMS over the remote control WebSocket: JSON metrics, cell administration, mobility, UE, slicing and radio commands. | [External NMS interface](#external-nms-interface) |

## dApp runtime

The dApp runtime is built with `-DENABLE_DAPP=ON`. It loads dApp packages from a catalogue, runs them in the gNB process
or in supervised worker processes, and connects them to hooks in the PHY and the scheduler:

- **Class B** hooks in the scheduler (MCS, PRB limits and assignment, TPC, layers), with an evaluation-only mode.
- **Class C** publications from the PHY (spectrum, SRS channel estimates for ISAC, interference maps), sent in process
  or over a shared memory ring to a separate process.
- **E3 agent**: the embedded E3 management agent, on a local socket and on E3AP over SCTP. E3 has no authentication,
  so the examples bind it to loopback.

| Item | Location |
|---|---|
| Runtime, E3 agent, IPC | `lib/dapp/`, `include/ocudu/dapp/` |
| PHY and scheduler hooks | `lib/phy/upper/dapp/`, `lib/scheduler/dapp/` |
| gNB service | `apps/services/dapp/` |
| Tools | `ocudu-dappctl`, `ocudu-dapp-package`, `ocudu-dapp-preflight` (`apps/tools/`) |
| Python E3 client | `python/ocudu_e3/` (package `ocudu-e3`) |
| Schemas | `schemas/dapp/`, `schemas/e3/` |
| Example configurations | `configs/dapp_rfsim/` (Class B, Class C in process and in a separate process, B and C together) |

The CMake options `ENABLE_E3` and `ENABLE_E3_ASN1_CODEC` (both on by default when `ENABLE_DAPP` is on) select the E3
agent and its APER codec. Class C metadata needs `flatc` and the FlatBuffers headers. `OCUDU_DAPP_LIBE3_INTEROP=ON`
builds libe3 (`third_party/libe3/`) and the interoperability tests against it. With `ENABLE_DAPP`, `make install`
also installs the dApp SDK (headers, schemas, CMake package `OCUDUDAppSDK` and the Python client).

## Build from source

### Requirements

On Ubuntu, the base build needs `cmake make gcc g++ pkg-config libfftw3-dev libmbedtls-dev libsctp-dev libyaml-cpp-dev
libgtest-dev` (see `docker/scripts/install_dependencies.sh`). DPDK, CUDA and the accelerator drivers are needed only
for the paths that use them; their versions and setup are in the deployment guides and in
[docs/nvidia_cuda_build.md](docs/nvidia_cuda_build.md).

### CMake options

| Option | Default | Description |
|---|---|---|
| `DU_SPLIT_TYPE` | `DYNAMIC` | DU split to build: `DYNAMIC`, `SPLIT_6`, `SPLIT_7_2`, `SPLIT_8`, `SPLIT_FAPI` |
| `ENABLE_DPDK` | `OFF` | DPDK (needed for ACC100 and the inline GPU path) |
| `ENABLE_PDSCH_HWACC`, `ENABLE_PUSCH_HWACC` | | ACC100 LDPC encoder and decoder |
| `ENABLE_CUDA` | `OFF` | NVIDIA CUDA acceleration |
| `ENABLE_DFT_GPU` | `OFF` | GPU PRACH detector (needs CUDA) |
| `ENABLE_GPU_FRONTHAUL` | `OFF` | GPU-backed DPDK mempools for inline fronthaul (needs DPDK, CUDA and DPDK gpudev) |
| `ENABLE_RFSIM` | `OFF` | OAI RF simulator radio |
| `ENABLE_DAPP` | `OFF` | dApp SDK and runtime |

### Build commands

```sh
mkdir -p build && cd build
cmake -DDU_SPLIT_TYPE=SPLIT_7_2 -DENABLE_DPDK=True -DASSERT_LEVEL=MINIMAL ../
make -j$(nproc)
```

`build.sh` runs these commands. For the ACC100 build, add `-DENABLE_PDSCH_HWACC=True -DENABLE_PUSCH_HWACC=True`; for the
GPU PRACH build, add `-DENABLE_DFT_GPU=ON`. For a dApp build, add `-DENABLE_DAPP=ON` (and `-DENABLE_RFSIM=ON` for the
examples in `configs/dapp_rfsim/`).

The build produces `apps/gnb/gnb`, `apps/cu/ocu`, `apps/cu_cp/ocucp`, `apps/cu_up/ocuup`, `apps/du/odu`,
`apps/du_low/odu_low` and, for `SPLIT_FAPI`, `odu_high` and `odu_low_fapi`.

## Getting started

Run the gNB with one or more configuration files. Files given later override earlier ones, and command line options
override the files (see [configs/readme.md](configs/readme.md)):

```sh
sudo ./build/apps/gnb/gnb -c configs/gnb_ru_liteon_tdd_n78_100mhz.yml
```

`run_stack.sh` starts the CU (`configs/cu.yml`) and then the DU of a split deployment, and writes the logs to
`logs/<timestamp>/`. `rfsim_multi_ue.sh` starts several OAI UEs against an RF simulator gNB and runs iperf on each.
The `docker/` folder has Docker Compose files for a gNB with a core, a CU/DU split and a Grafana monitoring stack
(see [docker/README.md](docker/README.md)).

## External NMS interface

The remote control WebSocket is enabled in the configuration. The port has no authentication, so keep it on loopback
or behind an authenticated proxy:

```yaml
remote_control:
  enabled: true
  bind_addr: 127.0.0.1
  port: 8001            # 8002 for the CU of a split (configs/cu.yml)
metrics:
  enable_json: true
```

Send `{"cmd": "metrics_subscribe"}` to receive the JSON metrics stream. Other commands are JSON objects with `cmd` and
their arguments, for example `cell_status`, `cell_lock`, `trigger_handover`, `ue_release`, `rrm_policy_ratio_set` and
`ru_gain_set`. TOSSI NMS uses this interface, through the agents in
[tossi-ran-services](https://github.com/TOSSI-Foundation/tossi-ran-services).

## Project layout

```text
apps/           gNB, CU, CU-CP, CU-UP, DU, DU-low and FAPI split applications, services and dApp tools
lib/            RAN libraries: PHY, MAC, scheduler, RLC, PDCP, RRC, NGAP, F1AP, E1AP, XnAP, E2, OFH, dApp
include/ocudu/  public headers (including the dApp ABI and the xSM library header)
configs/        example configurations (NTN, Sionna, handover, slicing, ML, FAPI split, dApp)
docs/           deployment and feature guides
ml/             ML training, serving, analysis and models
python/         ocudu_e3 Python E3 client
schemas/        dApp and E3 schemas
scripts/        NTN run and analysis scripts
third_party/    libe3 and asn1c
tools/rfsim/    RF simulator provisioning and test tools
utils/sionna/   Sionna channel export and demo
docker/         Docker Compose deployments
external/       header-only libraries included by OCUDU
tests/          unit, integration and interoperability tests
```

## License

OCUDU code is licensed under the BSD-3-Clause-Open-MPI licence (see [LICENSE](LICENSE)). Files written by the TOSSI
Foundation are licensed under the Apache License, Version 2.0 ([LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt)).
The dApp runtime is under BSD-3-Clause-Clear or BSD-3-Clause-Open-MPI as marked in each file. Each file states its
licence, and [NOTICE](NOTICE) and [COPYRIGHTS.txt](COPYRIGHTS.txt) list the other components. Portions of this
software may implement 3GPP specifications, which may be subject to additional licensing requirements.

## References

| Project | Use in this repository | Licence |
|---|---|---|
| [OCUDU](https://gitlab.com/ocudu/ocudu) (Software Radio Systems, OCUDU contributors) | Upstream project, release 26.10 | BSD-3-Clause-Open-MPI |
| [ocudu-dapp-platform](https://gitlab.com/ocudu/work_groups/wg2_ai_ran/ocudu-dapp-platform) (DeepSig Inc., OCUDU contributors) | dApp runtime, E3 agent, Class B/C hooks, Python E3 client, schemas | BSD-3-Clause-Clear, BSD-3-Clause-Open-MPI |
| libe3 (Northeastern University) | `third_party/libe3/`, E3AP interoperability | Apache-2.0 |
| asn1c (Lev Walkin, Mouse and contributors) | `third_party/asn1c/`, ASN.1 compiler for the E3 codecs | BSD-2-Clause |
| xSM (coRAN LABS) | Shared memory transport of the FAPI split (`include/ocudu/xsm/`, prebuilt) | Apache-2.0 |
| OpenAirInterface RF simulator (OpenAirInterface Software Alliance) | `lib/radio/rfsimulator/vendor/`, optional RF simulator radio | LicenseRef-CSSL-1.0 |
| Libraries in `external/` (fmt, CLI11, nlohmann/json, uWebSockets and others) | Included by OCUDU, listed in [COPYRIGHTS.txt](COPYRIGHTS.txt) | MIT, BSD-2-Clause, BSD-3-Clause, Apache-2.0, CC0-1.0, BSL-1.0 |
| [tossi-senf](https://github.com/TOSSI-Foundation/tossi-senf) | Sensing function library (`cmd/ocudu-sensing`) loaded by the `sensing` section | Apache-2.0 |
| [tossi-ran-services](https://github.com/TOSSI-Foundation/tossi-ran-services) | NMS agents that use the remote control interface | Apache-2.0 |
| 3GPP TS 38.413 | NG Application Protocol (NGAP) | Specification |
| 3GPP TS 38.473 | F1 Application Protocol (F1AP) | Specification |
| 3GPP TS 38.463 | E1 Application Protocol (E1AP) | Specification |
| 3GPP TS 38.423 | Xn Application Protocol (XnAP) | Specification |
| 3GPP TS 38.455 | NR Positioning Protocol A (NRPPa) | Specification |
| 3GPP TS 38.331 | NR Radio Resource Control (RRC) | Specification |
| 3GPP TS 28.541 | 5G Network Resource Model (RRMPolicyRatio) | Specification |
| 3GPP TS 38.482, TS 38.483, TS 23.137 | Ns interface and sensing function, as cited by the sensing service | Specification |
| O-RAN.WG4.CUS | O-RAN Open Fronthaul control, user and synchronisation plane | Specification |
| O-RAN E2SM-KPM, E2SM-RC | E2 service models | Specification |
| SCF-222 | Small Cell Forum 5G FAPI: PHY API | Specification |
