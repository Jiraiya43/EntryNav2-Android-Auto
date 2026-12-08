#!/bin/bash
# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Runs a command in the build image with the car system on /sysroot, or builds isolated SDK outputs with --sdk.
set -euo pipefail
project="$(cd "$(dirname "$0")/.." && pwd)"
security="$(docker info --format '{{json .SecurityOptions}}')"
user="$(id -u):$(id -g)"
if [[ "$security" == *name=rootless* ]]; then
    user=0:0
fi
run=(docker run --rm -u "$user" -w /work)
if [ "${1:-}" = "--sdk" ]; then
    shift
    if [ "${1:-}" != "make" ]; then
        echo "Usage: bash toolchain/tc.sh --sdk make -j4 all" >&2
        exit 1
    fi
    sdk="$project/artifacts/sdk"
    mkdir -p "$sdk"
    work="$(mktemp -d "$sdk/.work.XXXXXXXX")"
    trap 'rm -rf -- "$work"' EXIT
    tar -C "$project" --exclude='*.o' --exclude='*.d' --exclude='*.so' \
        -cf - Makefile VERSION core platform hmiapp tools | tar -C "$work" -xf -
    sdk_run=("${run[@]}" -v "$work:/work" entrynav2-sdk:4.7)
    "${sdk_run[@]}" "$@" SYSROOT=/opt/sdk
    for file in entry-aad aa-supervisor hmiapp/libEntryAad.so; do
        if [ ! -f "$work/$file" ]; then
            echo "SDK build did not produce $file" >&2
            exit 1
        fi
    done
    "${sdk_run[@]}" make -s sdk-link-check SYSROOT=/opt/sdk
    mkdir -p "$sdk/hmiapp"
    install -m 755 "$work/entry-aad" "$work/aa-supervisor" "$sdk/"
    install -m 755 "$work/hmiapp/libEntryAad.so" "$sdk/hmiapp/"
    echo "SDK outputs: $sdk"
    exit 0
fi
rootfs="${HU_ROOTFS:-$HOME/entrynav2/rootfs}"
if [ ! -e "$rootfs/lib/ld-linux-armhf.so.3" ]; then
    echo "Missing ARM loader in $rootfs/lib; set HU_ROOTFS to the head-unit firmware copy" >&2
    exit 1
fi
rootfs="$(cd "$rootfs" && pwd -P)"
exec "${run[@]}" -v "$project:/work" -v "$rootfs:/sysroot:ro" entrynav2-tc:4.7 "$@"
