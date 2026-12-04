#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# Fetch MMDVMHost (G4KLX, GPL-2.0-or-later) at the pinned commit into $1, for the opt-in oracle tests in this directory.
# Never committed: it lives under build/. Exits 2 (skip) when it can't be fetched, so an offline run skips cleanly.
set -u
DIR=${1:?usage: fetch.sh <dir ending in /mmdvmhost>}
case "$DIR" in
*/mmdvmhost) ;;
*) echo "fetch.sh: $DIR: the directory must end in /mmdvmhost" >&2; exit 1 ;;
esac
URL=${MMDVMHOST_URL:-https://github.com/g4klx/MMDVMHost.git}	# overridable: a test of the offline skip
PIN=6ffa6d354a2c185316201c27c831c766a25a5653	# 2026-11-08, the commit lyra XE1POC's fork pinned (its docs/protocol-sources.json)

if [ -f "$DIR/NXDNSACCH.cpp" ] && [ "$(git -C "$DIR" rev-parse HEAD 2>/dev/null)" = "$PIN" ]; then
	exit 0
fi
rm -rf "$DIR"
mkdir -p "$DIR"
if ! git -C "$DIR" init -q || ! git -C "$DIR" remote add origin "$URL" ||
   ! git -C "$DIR" fetch -q --depth 1 origin "$PIN" 2>/dev/null || ! git -C "$DIR" checkout -q FETCH_HEAD; then
	rm -rf "$DIR"
	echo "SKIP MMDVMHost oracle: could not fetch $URL at $PIN (offline?)"
	exit 2
fi
