#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 TOSSI Foundation
# SPDX-License-Identifier: Apache-2.0

# ntn_f1_netem.sh — drives the F1 netem delay of each satellite namespace from apps/examples/ntn/ntn_link_delay.
#
#   sudo scripts/ntn_f1_netem.sh [-g US] [-s US] -- -c configs/ntn/regen/satellites.yml [--isl 1:2]
#
#   -g US   one-way terrestrial gateway-to-CU delay added on top         (default 0)
#   -s US   apply a change only once it has moved this much              (default 20)
#   -b PATH ntn_link_delay binary                (default build_ntn/apps/examples/ntn/ntn_link_delay)
#
# Arguments after -- go to ntn_link_delay. Each of its lines, "<unix_ms> <sat> <f1_us> <feeder_us> <isl_us> <via>",
# sets the one-way delay on both ends of veth f1-sat<sat> (scripts/ntn_netns.sh), so each F1 direction carries the
# feeder link plus any ISL hop. A satellite with no path (f1 -1) loses every F1 packet until one returns. LEO delay
# moves at most 93 us/s (TR 38.821, Table 7.1-1), so a 20 us step keeps netem within a fraction of a slot of the orbit
# while changing it a few times a second at most; a change of route applies at once.

set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
GW_CU_US=0
STEP_US=20
BIN=$HERE/build_ntn/apps/examples/ntn/ntn_link_delay
while getopts "g:s:b:h" o; do
    case $o in
        g) GW_CU_US=$OPTARG ;;
        s) STEP_US=$OPTARG ;;
        b) BIN=$OPTARG ;;
        *) awk 'NR>1 { if (/^#/) { sub(/^# ?/,""); print } else exit }' "$0"; exit 1 ;;
    esac
done
shift $((OPTIND - 1))
[[ ${1:-} == -- ]] && shift

declare -A applied route
netem() {  # <sat> <netem arguments...>
    local sat=$1; shift
    tc qdisc change dev "f1-sat$sat" root netem "$@" limit 100000
    ip netns exec "sat$sat" tc qdisc change dev f1 root netem "$@" limit 100000
}
"$BIN" "$@" | while read -r _ sat f1_us feeder_us isl_us via; do
    ip link show "f1-sat$sat" &>/dev/null || continue
    if [[ $f1_us == -1 ]]; then
        [[ ${route[$sat]:-} == none ]] && continue
        netem "$sat" delay 0us loss 100%
        route[$sat]=none; applied[$sat]=
        echo "$(date -u +%FT%T.%6N) sat$sat F1 down: no gateway in view and no ISL neighbour with one"
        continue
    fi
    us=$(awk -v a="$f1_us" -v b="$GW_CU_US" 'BEGIN { printf "%d", a + b + 0.5 }')
    last=${applied[$sat]:-}
    if [[ -n $last && ${route[$sat]:-} == "$via" ]] && (( us - last < STEP_US && last - us < STEP_US )); then
        continue
    fi
    prev=${route[$sat]:-}
    if [[ -n $prev && $prev != "$via" ]]; then
        [[ $prev == none ]] || prev=sat$prev
        echo "$(date -u +%FT%T.%6N) sat$sat F1 rerouted: via sat$via (was $prev)"
    fi
    netem "$sat" delay "${us}us" loss 0%
    applied[$sat]=$us; route[$sat]=$via
    echo "$(date -u +%FT%T.%6N) sat$sat F1 one-way ${us} us (feeder ${feeder_us}, isl ${isl_us}, gw-cu ${GW_CU_US}, via $via)"
done
