#!/usr/bin/env bash
# Упаковка браузера в .deb: build-deb.sh <каталог сборки> <каталог для пакета>
# Сборка должна быть сконфигурирована с -DCMAKE_INSTALL_PREFIX=/usr.
set -euo pipefail

BUILD=$(realpath "$1")
OUT=$(realpath -m "$2")
SRC=$(cd "$(dirname "$0")/../.." && pwd)
VERSION=$(sed -n 's/^project(armbrowser VERSION \([0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt")
# shellcheck source=../wpe/version.env
. "$SRC/packaging/wpe/version.env"
REVISION=${GITHUB_RUN_NUMBER:-0}
PKG_VERSION="${VERSION}~ci${REVISION}"

root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
DESTDIR="$root" cmake --install "$BUILD"
# Инструмент проверки блокировщика нужен только в CI.
rm -f "$root/usr/bin/adblock-tool"
find "$root" -type f \( -name '*.so' -o -perm -u+x \) -exec sh -c 'file -b "$1" | grep -q ELF && strip --strip-unneeded "$1"' _ {} \;

# Зависимости по реально слинкованным библиотекам. Библиотеки движка лежат
# в /opt/armbrowser/wpe и приходят из пакета armbrowser-wpewebkit.
shlib=$(mktemp -d)
mkdir -p "$shlib/debian"
printf 'Source: armbrowser\n\nPackage: armbrowser\nArchitecture: arm64\n' > "$shlib/debian/control"
bins=$(find "$root" -type f -exec sh -c 'file -b "$1" | grep -q ELF && echo "$1"' _ {} \;)
# shellcheck disable=SC2086
depends=$(cd "$shlib" && dpkg-shlibdeps -O -l/opt/armbrowser/wpe/lib --ignore-missing-info $bins 2>/dev/null \
    | sed -n 's/^shlibs:Depends=//p')
rm -rf "$shlib"

mkdir -p "$root/DEBIAN"
cat > "$root/DEBIAN/control" <<CONTROL
Package: armbrowser
Version: ${PKG_VERSION}
Architecture: arm64
Maintainer: armbrowser
Installed-Size: $(du -sk "$root/usr" | cut -f1)
Depends: ${depends}, armbrowser-wpewebkit (>= ${WPE_VERSION}-${PKG_REVISION}), qml6-module-org-kde-kirigami, qml6-module-org-kde-kirigamiaddons-settings, qml6-module-org-kde-kirigamiaddons-formcard, qml6-module-org-kde-kirigamiaddons-delegates, qml6-module-qtcore, qml6-module-org-kde-iconthemes, qml6-module-qtquick-dialogs, fonts-noto-color-emoji, hunspell-ru, hunspell-en-us, qml6-module-qtquick-pdf, qt6-translations-l10n
Recommends: cups-client, qml6-module-org-kde-desktop, qml6-module-qtquick-layouts, qml6-module-qtquick-controls, qml6-module-qtquick-templates, qml6-module-qtquick-window, qml6-module-qtqml-workerscript
Section: web
Priority: optional
Description: Lightweight web browser for Radxa ROCK 5T
 Kirigami/Qt user interface on WPE WebKit with a resource budget that keeps
 the system responsive, background tab freezing and built-in ad blocking.
CONTROL

# Правило udev сработает со следующей загрузки; сейчас включаем учёт
# времени GPU напрямую.
cat > "$root/DEBIAN/postinst" <<'POSTINST'
#!/bin/sh
set -e
if [ "$1" = configure ]; then
    command -v udevadm >/dev/null 2>&1 && udevadm control --reload-rules || true
    # Новый значок — в кэши тем (GTK читает только кэш, KDE — каталоги).
    for theme in /usr/share/icons/hicolor /usr/share/icons/breeze-dark; do
        [ -f "$theme/icon-theme.cache" ] && command -v gtk-update-icon-cache >/dev/null 2>&1 \
            && gtk-update-icon-cache -q -f "$theme" || true
    done
    for f in /sys/bus/platform/drivers/panthor/*/profiling; do
        [ -w "$f" ] && echo 1 > "$f" || true
    done
fi
POSTINST
chmod 0755 "$root/DEBIAN/postinst"

mkdir -p "$OUT"
dpkg-deb --root-owner-group -Zxz --build "$root" "$OUT/armbrowser_${PKG_VERSION}_arm64.deb"
ls -la "$OUT"
