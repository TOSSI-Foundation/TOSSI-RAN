#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 TOSSI Foundation
# SPDX-License-Identifier: Apache-2.0

# ntn_netns.sh — network namespaces for the regenerative-payload testbeds, one per satellite-hosted gNB-DU.
#
#   sudo scripts/ntn_netns.sh up 1 2      # namespaces sat1, sat2
#   sudo scripts/ntn_netns.sh down 1 2
#
# The gNB-CU stays in the host namespace on bridge br-gs, 10.53.0.1/24. Satellite N gets namespace satN with:
#   f1-satN  10.53.0.(10+N)  F1-C and F1-U to the CU, via br-gs. netem on both ends, delay 0 until
#                            scripts/ntn_f1_netem.sh drives it from the orbit.
#   rf-satN  10.54.N.2/30    the rfsimulator link, host end 10.54.N.1. No qdisc: the service link delay is the
#                            DU's own emulated channel.
# NG and N3 stay in the host namespace, so only F1 crosses the emulated feeder link and ISL.

set -euo pipefail

usage() { awk 'NR>1 { if (/^#/) { sub(/^# ?/,""); print } else exit }' "$0"; exit 1; }
[[ $# -ge 2 ]] || usage
action=$1; shift

# Large enough that F1-U at a few hundred Mbit/s over a 20 ms one-way delay never tail-drops in netem.
NETEM_LIMIT=100000

up() {
    if ! ip link show br-gs &>/dev/null; then
        ip link add br-gs type bridge
        ip addr add 10.53.0.1/24 dev br-gs
        ip link set br-gs up
    fi
    for n in "$@"; do
        ns=sat$n
        ip netns list | grep -qw "$ns" && { echo "$ns exists, skipped"; continue; }
        ip netns add "$ns"
        ip -n "$ns" link set lo up

        ip link add "f1-$ns" type veth peer name f1 netns "$ns"
        ip link set "f1-$ns" master br-gs up
        ip -n "$ns" addr add "10.53.0.$((10 + n))/24" dev f1
        ip -n "$ns" link set f1 up

        ip link add "rf-$ns" type veth peer name rf netns "$ns"
        ip addr add "10.54.$n.1/30" dev "rf-$ns"
        ip link set "rf-$ns" up
        ip -n "$ns" addr add "10.54.$n.2/30" dev rf
        ip -n "$ns" link set rf up

        tc qdisc add dev "f1-$ns" root netem delay 0us limit $NETEM_LIMIT
        ip netns exec "$ns" tc qdisc add dev f1 root netem delay 0us limit $NETEM_LIMIT
        echo "$ns up: F1 10.53.0.$((10 + n)), rfsim 10.54.$n.2 (host end 10.54.$n.1)"
    done
}

down() {
    for n in "$@"; do
        ip link del "f1-sat$n" 2>/dev/null || true
        ip link del "rf-sat$n" 2>/dev/null || true
        ip netns del "sat$n" 2>/dev/null || true
    done
    # The bridge goes once no satellite is left on it.
    if ip link show br-gs &>/dev/null && [[ -z $(ls /sys/class/net/br-gs/brif 2>/dev/null) ]]; then
        ip link del br-gs
    fi
}

case $action in
    up) up "$@" ;;
    down) down "$@" ;;
    *) usage ;;
esac
