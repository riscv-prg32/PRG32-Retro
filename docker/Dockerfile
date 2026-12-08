# syntax=docker/dockerfile:1
#
# PRG32-retro reference environment. Every input is pinned:
#   * the base image by digest;
#   * Debian/Ubuntu packages from a dated snapshot.ubuntu.com archive, by version;
#   * Python packages from requirements.lock, by hash;
#   * llvm-mos, the free ROM replacements and the corpus by version/commit and SHA-256.
# Original Commodore or Amiga ROMs are never part of this image; mount them in
# ./roms-user for the optional oracles (docs/reproducibility.md).

ARG UBUNTU=ubuntu:24.04@sha256:168a88cc61bdd95c8f871e3903d4e0a525e340c2b28a70dadd6d1503ecc7c391

# ---------------------------------------------------------------- base system
FROM ${UBUNTU} AS base
ARG SNAPSHOT=20261201T000000Z
ENV DEBIAN_FRONTEND=noninteractive LANG=C.UTF-8 LC_ALL=C.UTF-8 TZ=UTC \
    SOURCE_DATE_EPOCH=1764547200 PYTHONDONTWRITEBYTECODE=1 PYTHONHASHSEED=0
# snapshot.ubuntu.com is served over HTTPS only, so the CA bundle is
# bootstrapped from the image's default archive, then reinstalled at its
# pinned version from the snapshot (the version lock below checks it).
COPY docker/apt-versions.txt /etc/prg32retro-apt-versions.txt
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates \
 && sed -i "s|http://archive.ubuntu.com/ubuntu/|https://snapshot.ubuntu.com/ubuntu/${SNAPSHOT}/|; \
            s|http://security.ubuntu.com/ubuntu/|https://snapshot.ubuntu.com/ubuntu/${SNAPSHOT}/|" \
        /etc/apt/sources.list.d/ubuntu.sources \
 && rm -rf /var/lib/apt/lists/* \
 && apt-get -o Acquire::Check-Valid-Until=false update \
 && apt-get install -y --no-install-recommends --allow-downgrades \
      $(awk '!/^#/ && NF {print $1"="$2}' /etc/prg32retro-apt-versions.txt) \
 && rm -rf /var/lib/apt/lists/*
RUN python3 - <<'EOF'
# Fail the build when a pinned package version differs from the lock.
import subprocess, sys
want = dict(l.split()[:2] for l in open("/etc/prg32retro-apt-versions.txt") if l.strip() and not l.startswith("#"))
bad = []
for pkg, ver in want.items():
    got = subprocess.run(["dpkg-query", "-W", "-f=${Version}", pkg], capture_output=True, text=True).stdout
    if got != ver:
        bad.append(f"{pkg}: want {ver}, got {got or 'missing'}")
if bad:
    sys.exit("apt version lock mismatch:\n" + "\n".join(bad))
EOF

# ------------------------------------------------------------- pinned downloads
FROM base AS downloads
ARG LLVM_MOS_VERSION=v23.4.0
ARG LLVM_MOS_SHA256=0b1dbc8a2b15db88a1a400a687ea24cf1a38548c5ba9fdd61a473e4580ba00c1
ARG OPEN_ROMS_COMMIT=ad178dbe4d48cd6a317737a8e0e7e662f7e33d32
ARG LAKKA_COMMIT=3aff0b1463f3e04beb4eea46e1f322c48adab4f8
COPY docker/roms.sha256 /tmp/roms.sha256
RUN set -eu; mkdir -p /opt/roms/c64 /opt/roms/amiga /opt/llvm-mos; cd /tmp \
 && curl -fsSL -o llvm-mos.tar.xz https://github.com/llvm-mos/llvm-mos-sdk/releases/download/${LLVM_MOS_VERSION}/llvm-mos-linux.tar.xz \
 && echo "${LLVM_MOS_SHA256}  llvm-mos.tar.xz" | sha256sum -c - \
 && tar -C /opt/llvm-mos --strip-components=1 -xJf llvm-mos.tar.xz && rm llvm-mos.tar.xz \
 && for f in kernal_generic.rom basic_generic.rom chargen_openroms.rom; do \
      curl -fsSL -o /opt/roms/c64/$f https://raw.githubusercontent.com/MEGA65/open-roms/${OPEN_ROMS_COMMIT}/bin/$f; done \
 && curl -fsSL -o /opt/roms/c64/LICENSE https://raw.githubusercontent.com/MEGA65/open-roms/${OPEN_ROMS_COMMIT}/LICENSE \
 && for f in aros-amiga-m68k-rom.bin aros-amiga-m68k-ext.bin; do \
      curl -fsSL -o /opt/roms/amiga/$f https://raw.githubusercontent.com/libretro/Lakka-LibreELEC/${LAKKA_COMMIT}/packages/lakka/lakka_depends/aros68kroms/files/$f; done \
 && cd /opt/roms && sha256sum -c /tmp/roms.sha256

# --------------------------------------------------------------- python + corpus
FROM base AS final
COPY requirements.lock /tmp/requirements.lock
RUN python3 -m venv /opt/venv \
 && /opt/venv/bin/pip install --no-cache-dir --require-hashes --no-deps -r /tmp/requirements.lock
ENV PATH=/opt/venv/bin:/opt/llvm-mos/bin:$PATH \
    PRG32_RETRO_M68K_PREFIX=m68k-linux-gnu- \
    PRG32_RETRO_ROMS=/opt/roms \
    PRG32_SDK=/corpus/PRG32 \
    PRG32_CORPUS=/corpus \
    PYTHONPATH=/work
COPY --from=downloads /opt/llvm-mos /opt/llvm-mos
COPY --from=downloads /opt/roms /opt/roms
COPY corpus/corpus.lock /corpus/corpus.lock
COPY tools/fetch_corpus.py /tmp/fetch_corpus.py
RUN python3 /tmp/fetch_corpus.py /corpus
# PRG32-retro itself is not baked in: services bind-mount the source at /work
# and run it from there, so a change in the tree needs no image rebuild.
RUN printf '#!/bin/sh\nexec python3 -m prg32retro "$@"\n' > /usr/local/bin/PRG32-retro \
 && chmod +x /usr/local/bin/PRG32-retro
WORKDIR /work
