#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# The codeplug regression check alone (docs/dev/cps-and-codeplug.md "Regression check"; tools/ci.sh step codeplug):
# its fixtures (the radio's codeplug code as cpsSim, sanitized, with each kind switch off, and as each radio), then
# site/tests/cpcheck.test.mjs. RFOUNDRY_CP_GOLDEN=update rewrites tests/vectors/codeplug: review the diff.
#   site/tests/cpcheck.sh
set -eu
cd "$(dirname "$0")/../.."
OUT=${RFOUNDRY_SITE_FIXTURES:-build/cpcheck}
${PYTHON:-python3} site/tests/fixtures.py --codeplug "$OUT"
RFOUNDRY_SITE_FIXTURES="$OUT" node --test site/tests/cpcheck.test.mjs
