# Build container for fractal-viewer.
#
# Linux image that cross-compiles a native Windows x86-64 executable with the
# llvm-mingw toolchain (clang + lld + libc++, UCRT runtime). The resulting .exe
# runs directly on Windows and uses the host GPU driver; nothing needs to be
# installed on the host besides Docker.
FROM ubuntu:24.04

ARG LLVM_MINGW_VERSION=20261202
ARG LLVM_MINGW_SHA256=a6e2251b0e80035795726afe6b8f5be7c095826ff28434188ce18c4b82f0802b

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      ca-certificates curl xz-utils git \
      cmake ninja-build \
      python3 python3-jinja2 \
 && rm -rf /var/lib/apt/lists/*

RUN set -eux; \
    name="llvm-mingw-${LLVM_MINGW_VERSION}-ucrt-ubuntu-22.04-x86_64"; \
    curl -fsSL -o /tmp/llvm-mingw.tar.xz \
      "https://github.com/mstorsjo/llvm-mingw/releases/download/${LLVM_MINGW_VERSION}/${name}.tar.xz"; \
    echo "${LLVM_MINGW_SHA256}  /tmp/llvm-mingw.tar.xz" | sha256sum -c -; \
    mkdir -p /opt/llvm-mingw; \
    tar -xJf /tmp/llvm-mingw.tar.xz -C /opt/llvm-mingw --strip-components=1; \
    rm /tmp/llvm-mingw.tar.xz

ENV PATH=/opt/llvm-mingw/bin:${PATH}
WORKDIR /src
