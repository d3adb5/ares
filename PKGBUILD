# Maintainer: SudoMaker
# Ares - Game streaming server with virtual display support

pkgname=ares
pkgver=0.7.0
pkgrel=1
pkgdesc="Self-hosted game streaming server with virtual display support"
arch=('x86_64')
url='https://github.com/d3adb5/ares'
license=('GPL-3.0-only')
install=ares.install

# Libraries are named by soname where their package provides it (makepkg pins
# the version): pacman then refuses an update that would break the binary.
# packaging/linux/Arch/ares.hook reports the rest after each update.
depends=(
  'avahi'
  'glibc'
  'libacl.so'
  'libcap.so'
  'libcrypto.so'
  'libcurl.so'
  'libdrm'
  'libevdev.so'
  'libgcc_s.so'
  'libminiupnpc.so'
  'libnuma.so'
  'libopus.so'
  'libpipewire-0.3.so'
  'libpulse.so'
  'libpulse-simple.so'
  'libssl.so'
  'libstdc++.so'
  'libsystemd.so'
  'libva.so'
  'libva-drm.so'
  'libwayland-client.so'
  'libx11'
  'libxcb'
  'libxfixes'
  'libxrandr'
  'libxtst'
  'mesa'
  'qt6-base'
  'qt6-svg'
  'udev'
  'vulkan-icd-loader'
)

makedepends=(
  'base-devel'
  'cmake'
  'git'
  'git-lfs'
  'nodejs'
  'npm'
  'plasma-wayland-protocols'
  'vulkan-headers'
)

optdepends=(
  'cuda: NVIDIA GPU encoding support'
  'evdi: Virtual display support for streaming to headless clients (AUR)'
  'gamescope-ares: isolated application sessions (d3adb5/gamescope, packaging/ares; plain gamescope as a fallback)'
  'hermes-kms: zero-copy Ares virtual displays and independent DRM devices'
  'kscreen: KDE Plasma Wayland virtual-display activation'
  'libva-mesa-driver: AMD GPU encoding support'
  'pipewire: private audio server per independent client session'
  'pipewire-pulse: PulseAudio clients in independent client sessions'
  'seatd: private seat brokers for experimental independent client sessions'
  'weston: experimental independent desktop client sessions'
  'wireplumber: links streams in the private audio server of independent client sessions'
  'wl-clipboard: Ares text clipboard synchronization on Wayland'
  'xclip: Ares text clipboard synchronization on X11'
)

# ares-rebrand: keep-begin
# Ares shares no file with hermes-streaming or the apollo (AUR) and sunshine
# packages, so it does not conflict with them. Ares and Hermes use the same default
# ports, so ares.service and hermes.service conflict at run time instead: starting
# one stops the other. ares-emu, an unrelated emulator, also installs /usr/bin/ares.
conflicts=('ares-emu')
# ares-rebrand: keep-end

# PyroWave (the pyrowave-shared library) is fetched and built from source at a
# pinned commit, so the encoder support (HAVE_PYROWAVE) is compiled in on any
# machine. The package ships the shared library itself, so no external PyroWave
# package is needed at runtime; the library loads Vulkan through volk, hence
# vulkan-icd-loader above. Bump the commit together with the API version the
# encoder code expects.
_pyrowave_commit=d2997ac172bdc00e29c58e3f2938acb7e94580bf

# Keep the separate ares-debug package. The main binary is still
# stripped, so nothing about the shipped package changes; what changes is that
# the symbols exist somewhere. Without them a user's crash report is a list of
# raw offsets into a stripped binary, which is exactly where the first two
# SIGSEGV reports stopped: the stack was there, and nothing could be said about
# what was on it. A debug package the reporter can install alongside turns
# `coredumpctl gdb` into an answer.
#
# Nothing is emitted unless the build environment asks for it: this relies on
# `debug` being in makepkg.conf's OPTIONS, which the CI container has and a
# plain local `makepkg` usually does not.

source=()
sha256sums=()

# Check out a single commit of a repository, without its history. A checkout
# already at that commit is reused, so rebuilding does not fetch again.
_fetch_commit() {
    local dir=$1 url=$2 commit=$3
    if [[ -d "${dir}/.git" && "$(git -C "${dir}" rev-parse HEAD)" == "${commit}" ]]; then
      return 0
    fi
    rm -rf "${dir}"
    git init -q "${dir}"
    git -C "${dir}" fetch -q --depth 1 "${url}" "${commit}"
    git -C "${dir}" checkout -q --detach FETCH_HEAD
}

prepare() {
    cd "${startdir}"
    # A source checkout already containing the submodules needs no mutation
    # of .git metadata (for example, when building in a restricted sandbox).
    if [[ ! -d third-party/moonlight-common-c/enet ]]; then
      git submodule update --init --recursive
    fi
    if command -v git-lfs >/dev/null 2>&1; then
      git lfs pull
    fi

    # The SDK is kept under build/, outside the Ares sources.
    local sdk="${startdir}/build/pyrowave-sdk"
    _fetch_commit "${sdk}/src" https://github.com/Themaister/pyrowave.git \
      "${_pyrowave_commit}"
    # PyroWave pins the Granite commit it builds against in its own checkout
    # script, and needs only these two of Granite's submodules.
    local granite_commit
    granite_commit="$(sed -n 's/^GRANITE_COMMIT=//p' "${sdk}/src/checkout_granite.sh")"
    _fetch_commit "${sdk}/src/Granite" https://github.com/Themaister/Granite.git \
      "${granite_commit}"
    git -C "${sdk}/src/Granite" submodule update --init --depth 1 \
      third_party/volk third_party/khronos/vulkan-headers
}

# Local builds are versioned by commit; CI stamps pkgver itself (its shallow checkout has no tags).
pkgver() {
    cd "${startdir}"
    if [[ ${BRANCH:-local} == local ]]; then
        printf '%s.r%s.g%s\n' "${pkgver%%.r*}" "$(git rev-list --count HEAD)" "$(git rev-parse --short=8 HEAD)"
    else
        echo "${pkgver}"
    fi
}

build() {
    cd "${startdir}"
    # Nightly CI stamps the short commit into pkgver (0.5.1+abc1234) and passes
    # the matching BUILD_VERSION, so the binary reports the commit it was built
    # from. A plain local `makepkg` inherits neither and falls back to pkgver.
    export BRANCH="${BRANCH:-local}"
    export BUILD_VERSION="${BUILD_VERSION:-${pkgver}}"
    export COMMIT="${COMMIT:-$(git rev-parse HEAD)}"

    local sdk="${startdir}/build/pyrowave-sdk"
    cmake -S "${sdk}/src" -B "${sdk}/build" \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="${sdk}/install" \
      -DCMAKE_INSTALL_LIBDIR=lib
    cmake --build "${sdk}/build"
    cmake --install "${sdk}/build"
    export PKG_CONFIG_PATH="${sdk}/install/share/pkgconfig${PKG_CONFIG_PATH:+:${PKG_CONFIG_PATH}}"
    # CMake looks pyrowave-shared up quietly and leaves the codec out when it is
    # missing; fail here rather than ship a package without it.
    pkg-config --exists pyrowave-shared

    # Published packages must ship NVENC, so CI fails without the CUDA toolkit;
    # local builds use it only when installed.
    cmake -S . -B build \
      -DCUDA_FAIL_ON_MISSING="$([[ ${BRANCH} == local ]] && echo OFF || echo ON)" \
      -DCMAKE_BUILD_TYPE=Release \
      -DBUILD_TESTS=OFF \
      -DSUNSHINE_REQUIRE_PYROWAVE=ON \
      -DSUNSHINE_BUNDLE_PYROWAVE=ON \
      -DCMAKE_INSTALL_PREFIX=/usr \
      -DSUNSHINE_EXECUTABLE_PATH=/usr/bin/ares \
      -DSUNSHINE_ASSETS_DIR=share/ares
    cmake --build build
}

package() {
    cd "${startdir}"
    DESTDIR="${pkgdir}" cmake --install build

    rm "${pkgdir}/usr/bin/sunshine"
    mv "${pkgdir}/usr/bin/sunshine-"* "${pkgdir}/usr/bin/ares"

    # CMake installs the codec privately under /usr/lib/ares with its RUNPATH.

    # The systemd unit generated by CMake is named sunshine.service; rename it
    # to ares.service so it does not collide with an apollo/sunshine install.
    if [[ -f "${pkgdir}/usr/lib/systemd/user/sunshine.service" ]]; then
      mv "${pkgdir}/usr/lib/systemd/user/sunshine.service" \
         "${pkgdir}/usr/lib/systemd/user/ares.service"
    fi

    install -Dm644 packaging/linux/Arch/ares.hook -t "${pkgdir}/usr/share/libalpm/hooks/"
    install -Dm755 packaging/linux/Arch/check-libs.sh "${pkgdir}/usr/share/libalpm/scripts/ares-libs"

    _hermes_migration_notice  # ares-rebrand: keep
}

# ares-rebrand: keep-begin
# Ares shares no path, group or account with Hermes, so both install side by side.
# What Hermes made as root is left alone; these move it over when replacing Hermes.
_hermes_migration_notice() {
    cat <<'NOTICE'
==> If migrating from Hermes (ares.conf's option names are renamed on Ares' first start):
==>   sudo install -d /etc/ares && sudo cp -n /etc/hermes/*.allow /etc/ares/ 2>/dev/null
==>   sudo systemd-sysusers   # creates the ares-session group
==> Session broker accounts (only with ares-session-broker), with Ares stopped:
==>   for u in $(getent passwd | cut -d: -f1 | grep '^hermes-s[0-9]'); do
==>     sudo usermod -l "ares-${u#hermes-}" -g ares-session -d "/var/lib/ares/sessions/ares-${u#hermes-}" -m "$u"
==>   done
==>   sudo install -d /var/lib/ares
==>   sudo sed 's/hermes-s/ares-s/g' /var/lib/hermes/session-users.map | sudo tee /var/lib/ares/session-users.map >/dev/null
==> Gamescope: Ares looks in /usr/lib/ares-gamescope (package gamescope-ares) first;
==>   gamescope-hermes-git can go once it is installed: sudo pacman -R gamescope-hermes-git
NOTICE
}
# ares-rebrand: keep-end

