#!/usr/bin/env bash
# Сборка WPE WebKit для armbrowser и упаковка в .deb.
#
# Запускается внутри контейнера ubuntu:26.04 (arm64) — так бинарники совпадают
# по ABI с Armbian/Ubuntu 26.04 на Radxa ROCK 5T.
#
# Движок ставится в отдельный префикс /opt/armbrowser/wpe, чтобы не
# конфликтовать с системными пакетами WebKit.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=version.env
source "$HERE/version.env"

WORK="${WORK:-$PWD/_wpe}"
PREFIX=/opt/armbrowser/wpe
JOBS="${JOBS:-$(nproc)}"
PKG_NAME=armbrowser-wpewebkit
PKG_VERSION="${WPE_VERSION}-${PKG_REVISION}"

log() { printf '\n=== %s [%s]\n' "$*" "$(date -u +%H:%M:%S)"; }

install_deps() {
    log "Установка зависимостей сборки"
    export DEBIAN_FRONTEND=noninteractive
    apt-get update
    apt-get install -y --no-install-recommends \
        ca-certificates curl xz-utils file dpkg-dev ccache \
        cmake ninja-build clang lld gperf ruby unifdef perl python3 pkgconf \
        libglib2.0-dev libsoup-3.0-dev libicu-dev libharfbuzz-dev \
        libfreetype-dev libfontconfig-dev libjpeg-dev libpng-dev libwebp-dev \
        libavif-dev libjxl-dev libwoff-dev liblcms2-dev libxml2-dev \
        libxslt1-dev libsqlite3-dev libepoxy-dev libgbm-dev libdrm-dev \
        libxkbcommon-dev libtasn1-6-dev libgcrypt20-dev libsystemd-dev \
        libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev \
        libgstreamer-plugins-bad1.0-dev libhyphen-dev libenchant-2-dev \
        libatk1.0-dev libatk-bridge2.0-dev libsysprof-capture-4-dev \
        libseccomp-dev bubblewrap xdg-dbus-proxy libexpat1-dev zlib1g-dev \
        libbrotli-dev libzstd-dev patch \
        meson libnghttp2-dev libpsl-dev libkrb5-dev \
        libssl-dev rustc cargo
    # cargo-c из репозитория, если есть; иначе build_rice соберёт его сам.
    apt-get install -y --no-install-recommends cargo-c || true
}

fetch_source() {
    log "Загрузка исходников WPE WebKit ${WPE_VERSION}"
    mkdir -p "$WORK"
    cd "$WORK"
    local tarball="wpewebkit-${WPE_VERSION}.tar.xz"
    if [ ! -f "$tarball" ]; then
        curl -fsSLO "https://wpewebkit.org/releases/${tarball}"
    fi
    echo "${WPE_SHA256}  ${tarball}" | sha256sum -c -
    rm -rf "wpewebkit-${WPE_VERSION}"
    tar xf "$tarball"
    # Собственные исправления движка (см. комментарии в патчах).
    local patch
    for patch in "$HERE"/patches/*.patch; do
        [ -e "$patch" ] || continue
        log "Патч $(basename "$patch")"
        patch -d "wpewebkit-${WPE_VERSION}" -p1 --forward < "$patch"
    done
}

# librice (rice-proto, rice-io): ICE для WebRTC выполняется в сетевом
# процессе, у процесса страницы в песочнице сети нет (без librice звонки
# не могли бы соединиться). Ставится в $PREFIX и входит в пакет движка.
build_rice() {
    log "librice ${RICE_VERSION}"
    mkdir -p "$WORK/rice"
    cd "$WORK/rice"
    local crate sum
    for crate in rice-proto rice-io; do
        case "$crate" in
            rice-proto) sum="$RICE_PROTO_SHA256" ;;
            rice-io) sum="$RICE_IO_SHA256" ;;
        esac
        if [ ! -f "$crate-${RICE_VERSION}.crate" ]; then
            curl -fsSL -o "$crate-${RICE_VERSION}.crate" "https://static.crates.io/crates/$crate/$crate-${RICE_VERSION}.crate"
        fi
        echo "${sum}  $crate-${RICE_VERSION}.crate" | sha256sum -c -
        rm -rf "$crate-${RICE_VERSION}"
        tar xzf "$crate-${RICE_VERSION}.crate"
    done
    if ! cargo cinstall --version >/dev/null 2>&1; then
        cargo install cargo-c --locked
        export PATH="$HOME/.cargo/bin:$PATH"
    fi
    # TLS для TURN — через системный OpenSSL (без rustls и его зависимостей).
    (cd "rice-proto-${RICE_VERSION}" && cargo cinstall --release --locked \
        --no-default-features --features capi,openssl \
        --prefix="$PREFIX" --libdir="$PREFIX/lib")
    (cd "rice-io-${RICE_VERSION}" && cargo cinstall --release --locked \
        --features capi --prefix="$PREFIX" --libdir="$PREFIX/lib")
}

# libsoup с исправлениями для работы через прокси (patches в libsoup/):
# HTTP/2 внутри CONNECT-туннеля и проверка живости HTTP/2-соединения (PING).
# Ставится в $PREFIX и входит в пакет движка: сетевой процесс находит её по
# RUNPATH раньше системной. Версия — как в Ubuntu, с её патчами.
build_libsoup() {
    local saved_pwd="$PWD"
    log "libsoup ${SOUP_VERSION}"
    mkdir -p "$WORK/soup"
    cd "$WORK/soup"
    local tarball="libsoup3_${SOUP_VERSION}.orig.tar.xz"
    if [ ! -f "$tarball" ]; then
        curl -fsSL -o "$tarball" "http://archive.ubuntu.com/ubuntu/pool/main/libs/libsoup3/${tarball}"
    fi
    echo "${SOUP_SHA256}  ${tarball}" | sha256sum -c -
    rm -rf "libsoup-${SOUP_VERSION}" build
    tar xf "$tarball"
    local patch
    while read -r patch; do
        [ -n "$patch" ] || continue
        patch -d "libsoup-${SOUP_VERSION}" -p1 --forward -s < "$HERE/libsoup/ubuntu/$patch"
    done < "$HERE/libsoup/ubuntu/series"
    for patch in "$HERE"/libsoup/*.patch; do
        log "Патч libsoup $(basename "$patch")"
        patch -d "libsoup-${SOUP_VERSION}" -p1 --forward < "$patch"
    done
    CFLAGS="-O2 ${TARGET_CPU_FLAGS}" meson setup build "libsoup-${SOUP_VERSION}" \
        --prefix="$PREFIX" --libdir=lib --buildtype=release \
        -Dtests=false -Ddocs=disabled -Dintrospection=disabled -Dvapi=disabled \
        -Dtls_check=false -Dsysprof=disabled -Dautobahn=disabled -Dpkcs11_tests=disabled \
        -Dgssapi=enabled -Dbrotli=enabled -Dntlm=disabled
    # -Dntlm — только вход Windows по ntlm_auth из winbind (его на плате нет);
    # сама проверка NTLM в libsoup встроена и работает без него.
    ninja -C build
    ninja -C build install
    cd "$saved_pwd"
}

configure_and_build() {
    # Rust-часть (librice) — под тот же процессор.
    export RUSTFLAGS="${RUSTFLAGS:-} -C target-cpu=${RUST_TARGET_CPU}"
    build_rice
    log "Конфигурация"
    cd "$WORK"
    export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
    export CC=clang CXX=clang++
    export CCACHE_DIR="${CCACHE_DIR:-$WORK/ccache}"
    export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-5G}"
    # Предкомпилированные заголовки WebKit делали больше половины файлов
    # некэшируемыми: каждая правка движка стоила час сборки. Без них ccache
    # кэширует всё, и повторная сборка с одним изменённым файлом идёт минуты.
    export CCACHE_SLOPPINESS="${CCACHE_SLOPPINESS:-include_file_mtime,include_file_ctime,time_macros,pch_defines}"
    # Без отладочной информации: она в разы увеличивает объём и время сборки.
    cmake -S "wpewebkit-${WPE_VERSION}" -B build -G Ninja \
        -DPORT=WPE \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_FLAGS_RELEASE="-O2 ${TARGET_CPU_FLAGS} -DNDEBUG -g0" \
        -DCMAKE_CXX_FLAGS_RELEASE="-O2 ${TARGET_CPU_FLAGS} -DNDEBUG -g0" \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache \
        -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
        -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON \
        -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld" \
        -DCMAKE_SHARED_LINKER_FLAGS="-fuse-ld=lld" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_INSTALL_RPATH="$PREFIX/lib" \
        -DENABLE_WPE_PLATFORM=ON \
        -DENABLE_WPE_LEGACY_API=OFF \
        -DENABLE_WPE_QT_API=OFF \
        -DENABLE_WPE_PLATFORM_DRM=OFF \
        -DENABLE_WPE_PLATFORM_WAYLAND=OFF \
        -DENABLE_WPE_PLATFORM_HEADLESS=OFF \
        -DENABLE_BUBBLEWRAP_SANDBOX=ON \
        -DENABLE_WEB_RTC=ON \
        -DUSE_GSTREAMER_WEBRTC=ON \
        -DUSE_LIBRICE=ON \
        -DENABLE_DOCUMENTATION=OFF \
        -DENABLE_INTROSPECTION=OFF \
        -DENABLE_WEBDRIVER=OFF \
        -DENABLE_SPEECH_SYNTHESIS=OFF \
        -DENABLE_MINIBROWSER=OFF \
        -DENABLE_API_TESTS=OFF \
        -DUSE_LIBBACKTRACE=OFF

    log "Сборка (-j${JOBS})"
    ccache -z || true
    ninja -C build -j "$JOBS"
    ccache -s -v || true
    # После движка: он собирается с системными заголовками той же версии
    # (иначе сменились бы пути включения и ccache пересобирал бы всё), а в
    # работе сетевой процесс берёт эту libsoup по RUNPATH.
    build_libsoup
}

package() {
    log "Упаковка ${PKG_NAME}_${PKG_VERSION}_arm64.deb"
    cd "$WORK"
    local root="$WORK/pkgroot"
    rm -rf "$root"
    DESTDIR="$root" ninja -C build install
    # librice — в пакет движка (только библиотеки).
    mkdir -p "$root$PREFIX/lib"
    cp -a "$PREFIX"/lib/librice-proto.so* "$PREFIX"/lib/librice-io.so* "$root$PREFIX/lib/"
    # libsoup с исправлениями — тоже (только библиотека).
    cp -a "$PREFIX"/lib/libsoup-3.0.so* "$root$PREFIX/lib/"

    # Убираем то, что приложению не нужно в рантайме.
    find "$root" -name '*.la' -delete
    find "$root$PREFIX/lib" -name '*.so*' -type f -exec strip --strip-unneeded {} + || true
    find "$root$PREFIX/libexec" -type f -perm -u+x -exec strip --strip-unneeded {} + 2>/dev/null || true

    # Зависимости вычисляем по реально слинкованным библиотекам.
    local shlib="$WORK/shlibdeps"
    rm -rf "$shlib"
    mkdir -p "$shlib/debian"
    printf 'Source: %s\n\nPackage: %s\nArchitecture: arm64\n' "$PKG_NAME" "$PKG_NAME" > "$shlib/debian/control"
    local bins
    bins=$(find "$root$PREFIX" -type f \( -name '*.so*' -o -perm -u+x \) -exec sh -c 'file -b "$1" | grep -q ELF && echo "$1"' _ {} \;)
    # shellcheck disable=SC2086
    local depends
    depends=$(cd "$shlib" && dpkg-shlibdeps -O -l"$root$PREFIX/lib" --ignore-missing-info $bins 2>/dev/null \
        | sed -n 's/^shlibs:Depends=//p')

    mkdir -p "$root/DEBIAN"
    local size
    size=$(du -sk "$root$PREFIX" | cut -f1)
    cat > "$root/DEBIAN/control" <<EOF
Package: ${PKG_NAME}
Version: ${PKG_VERSION}
Architecture: arm64
Maintainer: armbrowser
Installed-Size: ${size}
Depends: ${depends}, bubblewrap, xdg-dbus-proxy, gstreamer1.0-plugins-base, gstreamer1.0-plugins-good, gstreamer1.0-plugins-bad, gstreamer1.0-pipewire, gstreamer1.0-nice
Recommends: gstreamer1.0-libav
Section: web
Priority: optional
Description: WPE WebKit ${WPE_VERSION} for armbrowser
 Web engine built for the armbrowser web browser (Radxa ROCK 5T, RK3588).
 Installed into ${PREFIX}; does not conflict with system WebKit packages.
EOF
    mkdir -p "$WORK/out"
    dpkg-deb --root-owner-group -Zxz --build "$root" "$WORK/out/${PKG_NAME}_${PKG_VERSION}_arm64.deb"
    ls -la "$WORK/out"
}

case "${1:-all}" in
    deps) install_deps ;;
    fetch) fetch_source ;;
    build) configure_and_build ;;
    package) package ;;
    all) install_deps; fetch_source; configure_and_build; package ;;
    *) echo "usage: $0 [deps|fetch|build|package|all]" >&2; exit 2 ;;
esac
