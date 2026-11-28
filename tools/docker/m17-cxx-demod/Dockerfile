# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
#
# m17-cxx-demod's m17-mod and m17-demod (github.com/mobilinkd/m17-cxx-demod, GPL-3.0) and the Codec 2 tools, for the
# M17 cross-check (tools/bench/m17tool.py crosscheck, tests/hil/test_m17_crosscheck.py; docs/spec/m17.md 7.5). The
# image clones and builds them at a pinned commit; nothing of them enters this tree. run.sh builds and uses it.
FROM debian:trixie
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential cmake git ca-certificates pkg-config libcodec2-dev libboost-program-options-dev libgtest-dev \
    codec2 python3 python3-numpy python3-pytest python3-serial && \
    rm -rf /var/lib/apt/lists/*
ARG M17_CXX_COMMIT=9b8cec24d3f8d5e9f7f6e9c23661439e32343d6b
RUN git clone https://github.com/mobilinkd/m17-cxx-demod /opt/m17-cxx-demod && cd /opt/m17-cxx-demod && \
    git checkout "$M17_CXX_COMMIT" && git submodule update --init --recursive && \
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j4 --target m17-demod m17-mod && \
    install -m 755 build/apps/m17-mod build/apps/m17-demod /usr/local/bin/
