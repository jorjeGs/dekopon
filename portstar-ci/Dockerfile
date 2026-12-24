FROM docker.io/devkitpro/devkita64:20260219
RUN apt-get update \
 && apt-get install -y --no-install-recommends glslang-tools ccache meson ninja-build curl ca-certificates git pkg-config \
 && rm -rf /var/lib/apt/lists/*
RUN curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal --default-toolchain nightly \
 && . "$HOME/.cargo/env" && rustup component add rust-src rustfmt
ENV PATH="/root/.cargo/bin:/opt/devkitpro/tools/bin:/opt/devkitpro/devkitA64/bin:/opt/devkitpro/portlibs/switch/bin:${PATH}"
RUN dkp-pacman -S --needed --noconfirm switch-freetype switch-bzip2 switch-libpng switch-zlib switch-curl switch-libexpat switch-ntfs-3g switch-lwext4 switch-libjpeg-turbo \
 && rm -rf /opt/devkitpro/pacman/cache/*
ENV DEVKITPRO=/opt/devkitpro
WORKDIR /src
