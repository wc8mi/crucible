#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# Draws the mockups of docs/crucible/navigation-0.17.md again: render.sh [DIR] (default: the folder above this one). Needs
# the host tests' compiler and zlib. The program is built in a temporary folder and removed
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${1:-$here/..}
mkdir -p "$out"
out=$(cd "$out" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
make -s -C "$root/tests/host" -f Makefile -f "$here/mockup.mk" MOCKUP_OUT="$tmp" "$tmp/navMockup"
cd "$root/tests/host"
"$tmp/navMockup" "$out"
