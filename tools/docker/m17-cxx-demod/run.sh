#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
#
# Runs a command on this source tree in the M17 cross-check image (Dockerfile here), building it the first time:
#   tools/docker/m17-cxx-demod/run.sh python3 tools/bench/m17tool.py crosscheck
#   tools/docker/m17-cxx-demod/run.sh python3 -m pytest -q tests/hil/test_m17_crosscheck.py
# The tree is bind-mounted at its own path; the command runs as the calling user. Exit status 3 when Docker is missing.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
IMAGE=${RFOUNDRY_M17X_IMAGE:-rfoundry-m17-cxx-demod}
command -v docker > /dev/null 2>&1 || { echo "run.sh: docker is not installed" >&2; exit 3; }
docker image inspect "$IMAGE" > /dev/null 2>&1 || docker build -t "$IMAGE" "$HERE"
exec docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$ROOT:$ROOT" -w "$ROOT" "$IMAGE" "$@"
