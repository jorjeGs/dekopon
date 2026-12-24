FROM docker.io/devkitpro/devkita64:20260219
RUN apt-get update \
 && apt-get install -y --no-install-recommends glslang-tools ccache meson ninja-build curl ca-certificates git pkg-config \
 && rm -rf /var/lib/apt/lists/*
ENV RUST_NIGHTLY=nightly-2026-07-02
RUN curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal --default-toolchain ${RUST_NIGHTLY} --component rust-src --component rustfmt \
 && . "$HOME/.cargo/env" && cargo install --locked bindgen-cli cbindgen \
 && rustc --version && bindgen --version && cbindgen --version
ENV PATH="/root/.cargo/bin:/opt/devkitpro/tools/bin:/opt/devkitpro/devkitA64/bin:/opt/devkitpro/portlibs/switch/bin:${PATH}"
RUN dkp-pacman -S --needed --noconfirm switch-freetype switch-bzip2 switch-libpng switch-zlib switch-curl switch-libexpat switch-ntfs-3g switch-lwext4 switch-libjpeg-turbo \
 && rm -rf /opt/devkitpro/pacman/cache/*
RUN apt-get update && apt-get install -y --no-install-recommends bison flex python3-pip clang libclang-dev llvm-dev libdrm-dev libexpat1-dev && rm -rf /var/lib/apt/lists/* \
 && pip3 install --break-system-packages --no-cache-dir 'meson>=1.7' mako pyyaml && meson --version
ENV DEVKITPRO=/opt/devkitpro
WORKDIR /src
