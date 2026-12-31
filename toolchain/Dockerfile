# syntax=docker/dockerfile:1
#
# Reproducible N64 build environment for this project.
#
#   GCC 16.2 mips64-elf toolchain  (official RDK prebuilt .deb, checksum pinned)
#   Reality Dev Kit (ex-libdragon)  preview branch, commit pinned
#   Tiny3D                          main branch, commit pinned
#
# Every input is pinned by digest, checksum or commit hash. To move a pin,
# change the ARG below, rebuild, re-run the test suite and update
# docs/TOOLCHAIN.md.

FROM ubuntu:22.04@sha256:f8094bc50f643efc04935a4bc01e4050c7e117cfaefc6653c8215aa876f7762f

ARG TARGETARCH
ARG TOOLCHAIN_URL=https://github.com/n64brew/realitydevkit/releases/download/toolchain-continuous-prerelease
ARG TOOLCHAIN_SHA256_ARM64=eef4c87b9980e427fb46a99a0886e2bf38fe84fe84a3b8230985fedc89e391ef
ARG TOOLCHAIN_SHA256_AMD64=6ef5e56e717d36610116202e97717de1a18066d9be58e19167bfcbf0dda0ff00
ARG RDK_REPO=https://github.com/n64brew/realitydevkit
ARG RDK_COMMIT=69b2092cd429fdd4184dd3c9a7caf8a12a99ec1b
ARG T3D_REPO=https://github.com/HailToDodongo/tiny3d
ARG T3D_COMMIT=62e0695bab1b09d622b5a55bcee6e69446a77125

ENV N64_INST=/opt/libdragon
ENV PATH="${N64_INST}/bin:${PATH}"
ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      ca-certificates curl git make gcc g++ libc6-dev python3 xxd \
 && rm -rf /var/lib/apt/lists/*

# 1. Cross compiler. The release tag upstream is a rolling one, so the checksum
#    is what actually pins it: if upstream republishes, this step fails loudly.
RUN set -eux; \
    case "${TARGETARCH}" in \
      arm64) sum="${TOOLCHAIN_SHA256_ARM64}" ;; \
      amd64) sum="${TOOLCHAIN_SHA256_AMD64}" ;; \
      *) echo "unsupported arch ${TARGETARCH}"; exit 1 ;; \
    esac; \
    curl -fsSL -o /tmp/toolchain.deb "${TOOLCHAIN_URL}/gcc-toolchain-mips64-${TARGETARCH}.deb"; \
    echo "${sum}  /tmp/toolchain.deb" | sha256sum -c -; \
    dpkg -i /tmp/toolchain.deb; \
    rm /tmp/toolchain.deb; \
    mips64-elf-gcc --version | head -1

# 2. Reality Dev Kit (the continuation of libdragon), preview branch.
RUN set -eux; \
    git init -q /opt/src/rdk; cd /opt/src/rdk; \
    git remote add origin "${RDK_REPO}"; \
    git fetch -q --depth 1 origin "${RDK_COMMIT}"; \
    git checkout -q FETCH_HEAD; \
    ./build.sh --no-examples

# 3. Tiny3D: library, RSP microcode and the glTF importer.
RUN set -eux; \
    git init -q /opt/src/tiny3d; cd /opt/src/tiny3d; \
    git remote add origin "${T3D_REPO}"; \
    git fetch -q --depth 1 origin "${T3D_COMMIT}"; \
    git checkout -q FETCH_HEAD; \
    make -j"$(nproc)"; make install; \
    make -C tools/gltf_importer -j"$(nproc)"; make -C tools/gltf_importer install

RUN printf 'toolchain=%s\nrdk=%s\ntiny3d=%s\n' \
      "$(mips64-elf-gcc -dumpfullversion)" "${RDK_COMMIT}" "${T3D_COMMIT}" > /opt/pins.txt

WORKDIR /game
