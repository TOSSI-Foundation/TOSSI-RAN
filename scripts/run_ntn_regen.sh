#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 TOSSI Foundation
# SPDX-License-Identifier: Apache-2.0

# run_ntn_regen.sh — partial-regenerative NTN testbed: gNB-DU(s) on board, gNB-CU on the ground behind the gateway,
# F1 over the emulated feeder link (TR 38.821, Section 5.2.2), OAI nr-uesoftmodem over the rfsimulator.
#
#   ./scripts/run_ntn_regen.sh             # one satellite: DU sat1, the UE connects to it
#   MODE=isl ./scripts/run_ntn_regen.sh    # two satellites, both DUs on one CU: sat2's F1 relays over the ISL to sat1
#                                          # (TR 38.821, Section 8.4), the UE hears both and hands over sat1 -> sat2
#   MODE=isl_intradu ./scripts/run_ntn_regen.sh
#                                          # one DU on sat1 with a cell on each satellite, sat2's over the ISL; the
#                                          # handover is intra-DU (configs/ntn/regen/isl_intradu.yml)
#
# Env: HO_AT=off keeps the UE on satellite 1 in the ISL modes (no handover),
#      PLACE_ONLY=1 only places the satellites and stamps the epoch, for running the binaries by hand,
#      MIN_GW_EL=<deg> lowest gateway elevation holding a feeder link (default 10); below it F1 relays over the ISL,
#      PASS_START=horizon|zenith|<elevation deg> where satellite 1 is on its rising pass at the epoch (default horizon),
#      OAI=<tree>, BUILD=<build dir>, GW_CU_US=<terrestrial gateway-CU one-way us>,
#      EPOCH_LEAD=<s>, PING_TARGET, RUN_SECS (0 = until Ctrl-C), HO_AT=<s after the epoch, ISL modes>.
# In the ISL modes the source cell stops serving at HO_AT (t-Service), just after the HO command: a hard satellite switch.
# Logs: /tmp/cu_ntn_regen.log, /tmp/du_ntn_sat{1,2}.log, /tmp/ue_ntn_regen.log, /tmp/ntn_f1_netem.log.

set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
MODE=${MODE:-single}
BUILD=${BUILD:-$HERE/build_ntn}
CU_BIN=$BUILD/apps/cu/ocu
DU_BIN=$BUILD/apps/du/odu
REGEN=$HERE/configs/ntn/regen
SATS_CFG=$REGEN/satellites.yml
UE_CONF=ue.ntn.leo.rfsim.conf
OAI=${OAI:-}
if [[ -z $OAI ]]; then
    for cand in "$(dirname "$HERE")"/{OAI-RAN-rfsim,OAI_RAN,OAI-RAN,openairinterface5g} "$HOME/OAI_RAN"; do
        [[ -x $cand/cmake_targets/ran_build/build/nr-uesoftmodem ]] && OAI=$cand && break
    done
fi
OAI=${OAI:-$HOME/OAI_RAN}
UE=${UE:-$OAI/cmake_targets/ran_build/build/nr-uesoftmodem}
UECFG=${UECFG:-$HERE/configs/ntn/leo/$UE_CONF}

EPOCH_LEAD=${EPOCH_LEAD:-12}
GW_CU_US=${GW_CU_US:-0}
RUN_SECS=${RUN_SECS:-0}
TIME_DRIFT=${TIME_DRIFT:--40}
CU_LOG=/tmp/cu_ntn_regen.log
UE_LOG=/tmp/ue_ntn_regen.log
NETEM_LOG=/tmp/ntn_f1_netem.log
UE_RUNDIR=/tmp/ue_ntn_regen_run
CU_FIFO=/tmp/cu_ntn_regen.cmd
PING_LOG=/tmp/ntn_regen_ping.log
PASS_START=${PASS_START:-horizon}
MIN_GW_EL=${MIN_GW_EL:-10}
HO_AT=${HO_AT:-}
TSERVICE_CFG=/tmp/ntn_regen_sat1_tservice.yml

# The local OAI core (~/oai-cn5g), configs/ntn/regen/cu.yml. The UE credentials are those of
# configs/ntn/leo/ue.ntn.leo.rfsim.conf; PING_TARGET is the core's data network container.
PING_TARGET=${PING_TARGET:-192.168.70.135}

case $MODE in
    single) SATS=(1) ;;
    isl)    SATS=(1 2); CU_EXTRA_CFG=${CU_EXTRA_CFG:-$REGEN/cu_isl_mobility.yml} ;;
    isl_intradu)
            SATS=(1); CU_EXTRA_CFG=${CU_EXTRA_CFG:-$REGEN/cu_isl_mobility.yml} ;;
    *) echo "MODE must be single, isl or isl_intradu" >&2; exit 1 ;;
esac

for f in "$CU_BIN" "$DU_BIN" "$UE" "$UECFG" "$BUILD/apps/examples/ntn/ntn_link_delay"; do
    [[ -e $f ]] || { echo "missing: $f" >&2; exit 1; }
done

# [x]yz patterns, so pkill does not match its own command line.
kill_stack() {
    sudo pkill -9 -f '[n]r-uesoftmodem' 2>/dev/null || true
    sudo pkill -9 -f '[a]pps/du/odu' 2>/dev/null || true
    sudo pkill -9 -f '[a]pps/cu/ocu' 2>/dev/null || true
    sudo pkill -f '[n]tn_link_delay' 2>/dev/null || true
    for _ in $(seq 20); do
        pgrep -f '[n]r-uesoftmodem|[a]pps/du/odu|[a]pps/cu/ocu' >/dev/null || break
        sleep 0.25
    done
}
cleanup() {
    trap - EXIT INT TERM
    kill_stack
    sudo pkill -f "[p]ing -I oaitun_ue1" 2>/dev/null || true
    sudo "$HERE/scripts/ntn_netns.sh" down "${SATS[@]}" || true
    rm -f "$CU_FIFO"
    return 0
}
# Places both satellites for this run: satellite 1 at PASS_START on its rising pass, satellite 2 16 deg behind it in
# the same orbit. Prints the T+ seconds at which their elevations cross, the default handover time.
place_satellites() {
    python3 - "$SATS_CFG" "$PASS_START" <<'PY'
import math, re, sys
path, start = sys.argv[1], sys.argv[2]
RE, H, MU, SEP = 6356752.3, 600e3, 3.986004418e14, 16.0   # polar Earth radius (UE at the pole), altitude
r = RE + H
v = math.sqrt(MU / r)
w = math.degrees(v / r)                                   # orbital rate, deg/s
el = {"horizon": 0.0, "zenith": 90.0}.get(start)
el = float(start) if el is None else el
# Central angle between the UE and the satellite seen at elevation el: theta = acos(RE/r cos el) - el. Rising side < 0.
th1 = -(math.degrees(math.acos(RE / r * math.cos(math.radians(el)))) - el)
def state(th):
    t = math.radians(th)
    return (0.0, r * math.sin(t), r * math.cos(t)), (0.0, v * math.cos(t), -v * math.sin(t))
s = open(path).read()
blocks = list(re.finditer(r"pos_x: \S+\n\s+pos_y: \S+\n\s+pos_z: \S+\n\s+vel_x: \S+\n\s+vel_y: \S+\n\s+vel_z: \S+", s))
# The satellites in file order: satellite 1 at the start, satellite 2 trailing. Last block first keeps the spans valid.
for m, th in reversed(list(zip(blocks, (th1, th1 - SEP)))):
    (x, y, z), (vx, vy, vz) = state(th)
    blk = (f"pos_x: {x:.1f}\n        pos_y: {y:.1f}\n        pos_z: {z:.1f}\n"
           f"        vel_x: {vx:.2f}\n        vel_y: {vy:.2f}\n        vel_z: {vz:.2f}")
    s = s[:m.start()] + blk + s[m.end():]
open(path, "w").write(s)
print(round((SEP / 2 - th1) / w))
PY
}
cross_at=$(place_satellites)
HO_AT=${HO_AT:-$((cross_at + 2))}
echo "== satellite 1 at '$PASS_START' at the epoch, elevations cross at T+${cross_at}s, handover at T+${HO_AT}s"
# HO_AT=off keeps the UE on satellite 1: no handover, no t-Service.
[[ $HO_AT == off ]] && HO_AT=100000

# The DUs parse the epoch once at startup, but it has to name the moment the UE connects.
epoch_unix=$(( $(date +%s) + EPOCH_LEAD ))
sed -i "s/epoch_timestamp: '[^']*'/epoch_timestamp: '$(date -u -d "@$epoch_unix" '+%Y-%m-%dT%H:%M:%S')'/" "$SATS_CFG"
grep -m1 'epoch_timestamp:' "$SATS_CFG"
# Satellite 1's cell stops serving its area at HO_AT (t-Service, TS 38.331 SIB19), half a second after the handover
# command, so the UE completes a hard switch: the target is alone on air while it synchronises (TS 38.300,
# 16.14.3.2.3). The OAI nrUE mis-synchronises to a target sharing the carrier with a cell still on air.
tservice=$(date -u -d "@$((epoch_unix + HO_AT))" '+%Y-%m-%dT%H:%M:%S')
printf 'cell_cfg:\n  ntn:\n    t_service: %s\n' "'$tservice'" > "$TSERVICE_CFG"
sed -i "s/t_service: '[^']*'/t_service: '$tservice'/" "$REGEN/isl_intradu.yml"
if [[ ${PLACE_ONLY:-0} == 1 ]]; then
    echo "== PLACE_ONLY: satellites placed and epoch stamped in $SATS_CFG; start the binaries within ${EPOCH_LEAD}s"
    exit 0
fi

trap cleanup EXIT INT TERM

echo "== mode $MODE: satellites ${SATS[*]}"
kill_stack
sudo "$HERE/scripts/ntn_netns.sh" down 1 2 >/dev/null 2>&1 || true
sudo "$HERE/scripts/ntn_netns.sh" up "${SATS[@]}"

# Root-owned logs from an earlier run would both block the rewrite and satisfy the waits below.
sudo rm -f "$CU_LOG" /tmp/du_ntn_sat{1,2}.log "$UE_LOG"

wait_log() {  # <file> <regex> <secs> <what>
    for _ in $(seq "$3"); do
        sudo grep -qaiE "$2" "$1" 2>/dev/null && return 0
        sleep 1
    done
    echo "no $4 after $3 s, tail of $1:" >&2
    sudo tail -20 "$1" >&2 2>/dev/null || true
    exit 1
}

echo "== netem driver (log: $NETEM_LOG)"
setsid sudo "$HERE/scripts/ntn_f1_netem.sh" -g "$GW_CU_US" -b "$BUILD/apps/examples/ntn/ntn_link_delay" -- \
    -c "$SATS_CFG" --isl 1:2 --min_gw_elevation "$MIN_GW_EL" < /dev/null > "$NETEM_LOG" 2>&1 &
disown
# F1 Setup must already see the feeder delay.
wait_log "$NETEM_LOG" "sat1 F1 one-way" 10 "first netem update"

# The CU takes console commands on stdin. A fifo held open at both ends gives it a stdin that never reaches EOF, so
# the "ho" below can be sent later in the run.
rm -f "$CU_FIFO"; mkfifo "$CU_FIFO"
exec 9<>"$CU_FIFO"
echo "== CU (log: $CU_LOG)"
setsid sudo "$CU_BIN" -c "$REGEN/cu.yml" ${CU_EXTRA_CFG:+$(printf -- "-c %s " $CU_EXTRA_CFG)} \
    < "$CU_FIFO" > /tmp/cu_ntn_regen_stdout.log 2>&1 &
disown
wait_log "$CU_LOG" "NG Setup Procedure.*(finished successfully|succeeded)" 60 "NG setup"

start_du() {  # <sat>
    local n=$1 extra=()
    echo "== DU sat$n in netns sat$n (log: /tmp/du_ntn_sat$n.log)"
    [[ $MODE != single ]] && extra+=(-c "$REGEN/du_rfsim_client.yml")
    [[ $n != 1 ]] && extra+=(-c "$REGEN/du_sat$n.yml")
    [[ $MODE == isl && $n == 1 ]] && extra+=(-c "$TSERVICE_CFG")
    [[ $MODE == isl_intradu ]] && extra+=(-c "$REGEN/isl_intradu.yml")
    setsid sudo ip netns exec "sat$n" "$DU_BIN" -c "$REGEN/du_sat1.yml" "${extra[@]}" -c "$SATS_CFG" \
        < /dev/null > "/tmp/du_ntn_sat${n}_stdout.log" 2>&1 &
    disown
}

# Satellite 1's DU first. In MODE=isl satellite 2's joins only once the UE is camped on satellite 1: the OAI UE
# syncs to whichever cell it hears first, and does not rank co-channel cells by power.
start_du 1
if [[ $MODE == single ]]; then
    wait_log /tmp/du_ntn_sat1.log "F1 Setup: Procedure completed successfully" 60 "F1 setup of sat1"
fi

mkdir -p "$UE_RUNDIR"
cd "$UE_RUNDIR"
ue_args=(-O "$UECFG" --band 256 -C 2185000000 --CO -190000000 -r 52 --numerology 0 --ssb 62 --rfsim
         --time-sync-I 0.1 --ntn-initial-time-drift "$TIME_DRIFT")
if [[ $MODE != single ]]; then
    # The UE is the rfsimulator server and every DU stream connects to it, so their samples sum on one stream and
    # each keeps its own emulated service link. The DUs retry until it listens.
    ue_args+=(--rfsimulator.[0].serveraddr server)
else
    for _ in $(seq 30); do
        sudo ip netns exec sat1 ss -ltn 2>/dev/null | grep -q ':4043 ' && break
        sleep 1
    done
    ue_args+=(--rfsimulator.[0].serveraddr 10.54.1.2)
fi
echo "== UE (log: $UE_LOG)"
setsid sudo "$UE" "${ue_args[@]}" ${UE_EXTRA_ARGS:-} < /dev/null > "$UE_LOG" 2>&1 &
disown

wait_log /tmp/du_ntn_sat1.log "F1 Setup: Procedure completed successfully" 60 "F1 setup of sat1"
wait_log "$UE_LOG" "Interface oaitun_ue1 successfully configured" 180 "PDU session"
echo "== attached, $(ip -4 -br addr show oaitun_ue1 | awk '{print $3}')"
if [[ $MODE == isl ]]; then
    start_du 2
    wait_log /tmp/du_ntn_sat2.log "F1 Setup: Procedure completed successfully" 60 "F1 setup of sat2"
fi
sleep 2
grep -h "F1 one-way" "$NETEM_LOG" | tail -${#SATS[@]}
echo "== ping (service-link RTT + 2 x F1 one-way + scheduling)"
ping -I oaitun_ue1 -c 5 -W 5 "$PING_TARGET" || true

# Continuous ping for the whole run, for scripts/leo_tracker.py: its sequence gaps are the outages, the handover
# interruption included.
ping -I oaitun_ue1 -D -i 0.2 "$PING_TARGET" > "$PING_LOG" 2>&1 &

if [[ $MODE != single && $HO_AT != 100000 ]]; then
    # The handover is scheduled from the geometry: HO_AT seconds after the epoch, by default T+130 s, just past the
    # elevation crossover of configs/ntn/regen/satellites.yml, where both service links are as long and the UE's
    # timing advance barely moves. The command goes half a second ahead of the source cell's t-Service.
    now=$(date +%s)
    (( epoch_unix + HO_AT - 1 > now )) && { echo "== waiting for T+${HO_AT}s"; sleep $((epoch_unix + HO_AT - 1 - now)); }
    sleep 0.5
    rnti=$(sudo grep -ao 'c-rnti=0x[0-9a-f]*' "$CU_LOG" | tail -1 | sed 's/.*0x//' || true)
    [[ -n $rnti ]] || { echo "no UE C-RNTI in $CU_LOG" >&2; exit 1; }
    # The cell the UE camped on, from its measurement reports; satellite 1 when it has sent none yet.
    src_pci=$(sudo grep -aoE 'serving_pci=[0-9]+' "$CU_LOG" | tail -1 | cut -d= -f2 || true)
    src_pci=${src_pci:-1}
    dst_pci=$((3 - src_pci))
    echo "== T+${HO_AT}s: ho $src_pci $rnti $dst_pci 00101 1 (satellite $src_pci -> $dst_pci)"
    echo "ho $src_pci $rnti $dst_pci 00101 1" >&9
    wait_log "$CU_LOG" "Handover.*(finished successfully|completed)" 30 "handover completion"
    sleep 5
    echo "== after the handover:"
    sudo grep -aiE "handover" "$CU_LOG" | grep -iE "start|finish|complet|fail" | tail -4 | cut -c1-160
    awk '/icmp_seq/ { split($5, a, "="); seq = a[2]; if (last && seq > last + 1) printf "   ping gap: %d lost (%.1f s)\n", seq - last - 1, (seq - last - 1) * 0.2; last = seq }' "$PING_LOG"
fi

echo "Ctrl-C to stop."
start=$SECONDS
while pgrep -f '[n]r-uesoftmodem' >/dev/null; do
    (( RUN_SECS > 0 && SECONDS - start >= RUN_SECS )) && break
    sleep 1
done
