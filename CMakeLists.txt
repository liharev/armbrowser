cmake_minimum_required(VERSION 3.25)

project(armbrowser VERSION 0.10.10 LANGUAGES C CXX)

set(QT_MIN_VERSION 6.8)
set(KF_MIN_VERSION 6.10)

find_package(ECM ${KF_MIN_VERSION} REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(ECMQmlModule)
include(FeatureSummary)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core DBus Network Gui GuiPrivate Qml Quick QuickControls2 Widgets OpenGL PrintSupport)
find_package(KF6 ${KF_MIN_VERSION} REQUIRED COMPONENTS CoreAddons I18n Config Kirigami)

# Движок собирается отдельно (packaging/wpe) и ставится в /opt/armbrowser/wpe.
set(ARMBROWSER_WPE_PREFIX "/opt/armbrowser/wpe" CACHE PATH "Prefix of the armbrowser WPE WebKit build")
list(PREPEND CMAKE_PREFIX_PATH "${ARMBROWSER_WPE_PREFIX}")
set(ENV{PKG_CONFIG_PATH} "${ARMBROWSER_WPE_PREFIX}/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
find_package(PkgConfig REQUIRED)
find_package(ZLIB REQUIRED)
pkg_check_modules(WPE REQUIRED IMPORTED_TARGET wpe-webkit-2.0 wpe-platform-2.0)
pkg_check_modules(EPOXY REQUIRED IMPORTED_TARGET epoxy)
pkg_check_modules(HUNSPELL REQUIRED IMPORTED_TARGET hunspell)
pkg_check_modules(WPE_EXTENSION REQUIRED IMPORTED_TARGET wpe-web-process-extension-2.0)
pkg_check_modules(SOUP REQUIRED IMPORTED_TARGET libsoup-3.0)

add_subdirectory(src)

feature_summary(WHAT ALL INCLUDE_QUIET_PACKAGES FATAL_ON_MISSING_REQUIRED_PACKAGES)
