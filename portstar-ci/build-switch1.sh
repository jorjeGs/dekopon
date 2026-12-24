#!/usr/bin/env bash
# PortStar CI: builds the Switch 1 NRO of our Dekopon fork inside the portstar-switch1 image.
# The repo is mounted at /src; sibling deps live in /src/portstar-deps (cloned by the workflow).
set -euo pipefail
: "${DEVKITPRO:=/opt/devkitpro}"
cd /src
DEPS=/src/portstar-deps
export PATH="/root/.cargo/bin:${PATH}"

# dekodef / dekomme (host tools deko3d-ex needs to generate its headers)
if ! command -v dekodef >/dev/null 2>&1 && [ -d "$DEPS/dekotools" ]; then
  echo ">>> dekotools (host tools)"
  ( cd "$DEPS/dekotools" && rm -rf /tmp/dekotools-build && meson setup /tmp/dekotools-build --prefix=/usr/local >/dev/null && ninja -C /tmp/dekotools-build >/dev/null && meson install -C /tmp/dekotools-build >/dev/null )
fi

echo ">>> deko3d-ex + libnx-dlink"
make -C "$DEPS/deko3d-ex" -j"$(nproc)"
make -C "$DEPS/libnx-dlink" -j"$(nproc)"

echo ">>> libuamrt (host + dnro + rust sysroot)"
if [ -f "$DEPS/libuamrt/build-dnro/source/uamrt.dnro" ] && [ -x "$DEPS/libuamrt/build/source/uamrt" ]; then echo "    (ya construido, se omite)"; else (
  cd "$DEPS/libuamrt"
  ./cross/rust/build-std-sysroot.sh
  meson setup build --wipe 2>/dev/null || meson setup build
  ninja -C build
  meson setup build-dnro --cross-file cross/switch-dnro.cross -Druntime=true -Ddnro=true -Ddlink_dir="$DEPS/libnx-dlink" --wipe 2>/dev/null || \
    meson setup build-dnro --cross-file cross/switch-dnro.cross -Druntime=true -Ddnro=true -Ddlink_dir="$DEPS/libnx-dlink"
  ninja -C build-dnro
); fi

echo ">>> nxvk dnro glue (archives built on the host by the workflow)"
( cd "$DEPS/nxvk" && DLINK="$DEPS/libnx-dlink" bash switch/build/build-dnro.sh )

echo ">>> cmake configure"
cmake -S . -B build/switch \
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DENABLE_LSFG=OFF \
  -DDEKO3D_EX_ROOT="$DEPS/deko3d-ex" \
  -DDLINK_ROOT="$DEPS/libnx-dlink" \
  -DUAMRT_ROOT="$DEPS/libuamrt" \
  -DNXVK_ROOT="$DEPS/nxvk" \
  "$@"

echo ">>> build citra_switch_nro"
cmake --build build/switch --target citra_switch_nro -j"$(nproc)"
ls -la build/switch/src/citra_switch/dekopon.nro
