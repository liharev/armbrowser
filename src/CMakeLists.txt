set(ARMBROWSER_EXTENSIONS_INSTALL_DIR "${KDE_INSTALL_FULL_LIBDIR}/armbrowser/extensions")

qt_add_executable(armbrowser
    main.cpp
)

qt_add_qml_module(armbrowser
    URI org.armbrowser
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/BrowserToolBar.qml
        qml/TabStrip.qml
        qml/TabPage.qml
        qml/ScriptDialog.qml
        qml/ResourceIndicator.qml
        qml/ResourceChart.qml
        qml/AdmissionMessage.qml
        qml/PageContextMenu.qml
        qml/DownloadsButton.qml
        qml/settings/SettingsGeneralPage.qml
        qml/settings/SettingsNetworkPage.qml
        qml/settings/SettingsPerformancePage.qml
        qml/settings/SettingsAdBlockPage.qml
        qml/settings/SettingsSitesPage.qml
        qml/settings/SettingsIdentityPage.qml
        qml/LibraryDialog.qml
        qml/BookmarksBar.qml
        qml/BookmarkEditDialog.qml
        qml/CertificateWarning.qml
        qml/PdfViewer.qml
        qml/WindowControls.qml
        qml/WindowResizeEdges.qml
    SOURCES
        webview/GRef.h
        webview/ArmDisplayQt.h webview/ArmDisplayQt.cpp
        webview/ArmViewQt.h webview/ArmViewQt.cpp
        webview/ArmWebView.h webview/ArmWebView.cpp
        webview/WebEngine.h webview/WebEngine.cpp
        webview/NetworkSettings.h webview/NetworkSettings.cpp
        browser/TabModel.h browser/TabModel.cpp
        browser/UrlUtils.h browser/UrlUtils.cpp
        browser/DownloadModel.h browser/DownloadModel.cpp
        browser/History.h browser/History.cpp
        browser/Favicons.h browser/Favicons.cpp
        browser/AppSettings.h browser/AppSettings.cpp
        browser/SitePermissions.h browser/SitePermissions.cpp
        browser/SingleInstance.h browser/SingleInstance.cpp
        browser/HangWatchdog.h browser/HangWatchdog.cpp
        browser/WindowState.h browser/WindowState.cpp
        browser/LayoutFix.h browser/LayoutFix.cpp
        browser/Printing.h browser/Printing.cpp
        browser/SiteIdentity.h browser/SiteIdentity.cpp
        resources/CgroupScope.h resources/CgroupScope.cpp
        resources/ResourceManager.h resources/ResourceManager.cpp
        adblock/FilterConverter.h adblock/FilterConverter.cpp
        adblock/AdBlocker.h adblock/AdBlocker.cpp
)

# Подкаталоги нужны и коду регистрации QML-типов, который включает
# заголовки по имени файла.
target_include_directories(armbrowser PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/adblock
    ${CMAKE_CURRENT_SOURCE_DIR}/browser
    ${CMAKE_CURRENT_SOURCE_DIR}/resources
    ${CMAKE_CURRENT_SOURCE_DIR}/webview
)
target_compile_definitions(armbrowser PRIVATE
    ARMBROWSER_VERSION="${PROJECT_VERSION}"
    # Номер сборки CI (тот же, что в версии пакета ~ciN); 0 — локальная сборка.
    ARMBROWSER_BUILD_NUMBER=$<IF:$<BOOL:$ENV{GITHUB_RUN_NUMBER}>,$ENV{GITHUB_RUN_NUMBER},0>
    ARMBROWSER_EXTENSIONS_DIR="${ARMBROWSER_EXTENSIONS_INSTALL_DIR}"
    QT_NO_KEYWORDS
)
# GObject-сигналы и G_DEFINE_TYPE несовместимы с ключевыми словами Qt
# (signals/slots), поэтому используются только Q_SIGNALS/Q_SLOTS.

target_link_libraries(armbrowser PRIVATE
    Qt6::Core Qt6::DBus Qt6::Network Qt6::Gui Qt6::GuiPrivate Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Widgets Qt6::OpenGL Qt6::PrintSupport
    KF6::CoreAddons KF6::I18n KF6::ConfigCore
    PkgConfig::WPE PkgConfig::EPOXY PkgConfig::HUNSPELL ZLIB::ZLIB
)

# Библиотеки движка лежат вне стандартных путей.
set_target_properties(armbrowser PROPERTIES
    INSTALL_RPATH "${ARMBROWSER_WPE_PREFIX}/lib"
    BUILD_RPATH "${ARMBROWSER_WPE_PREFIX}/lib"
)

install(TARGETS armbrowser ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})

# Расширение веб-процесса: сообщает браузеру PID процесса страницы
# (см. extension/armbrowser-extension.c). Загружается самим WebKit.
add_library(armbrowser-extension MODULE extension/armbrowser-extension.c)
target_link_libraries(armbrowser-extension PRIVATE PkgConfig::WPE_EXTENSION PkgConfig::SOUP)
set_target_properties(armbrowser-extension PROPERTIES
    PREFIX "lib"
    C_VISIBILITY_PRESET hidden
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/extensions"
    INSTALL_RPATH "${ARMBROWSER_WPE_PREFIX}/lib"
)
install(TARGETS armbrowser-extension DESTINATION ${ARMBROWSER_EXTENSIONS_INSTALL_DIR})
install(FILES org.armbrowser.ArmBrowser.desktop DESTINATION ${KDE_INSTALL_APPDIR})
# Значок: светлый вариант — в hicolor (SVG и растровые размеры), тёмный —
# в Breeze Dark (apps/48 — масштабируемый каталог значков программ 48–256,
# меньшие размеры тема берёт из него же).
install(FILES icons/org.armbrowser.ArmBrowser.svg
    DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps)
foreach(size 16 22 24 32 48 64 96 128 192 256 512)
    install(FILES icons/light/${size}.png
        DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/${size}x${size}/apps
        RENAME org.armbrowser.ArmBrowser.png)
endforeach()
install(FILES icons/dark/org.armbrowser.ArmBrowser.svg
    DESTINATION ${KDE_INSTALL_ICONDIR}/breeze-dark/apps/48)
qt_add_resources(armbrowser "icons"
    PREFIX "/"
    FILES icons/org.armbrowser.ArmBrowser.svg
)
# Учёт времени GPU по процессам (индикатор ресурсов показывает долю браузера).
install(FILES ../packaging/udev/70-armbrowser-gpu-profiling.rules DESTINATION lib/udev/rules.d)

# Проверка блокировщика рекламы на реальных списках (запускается в CI).
if(BUILD_TESTING)
    add_executable(adblock-tool ../tests/adblock_tool.cpp adblock/FilterConverter.cpp)
    target_include_directories(adblock-tool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(adblock-tool PRIVATE Qt6::Core PkgConfig::WPE)
    set_target_properties(adblock-tool PROPERTIES BUILD_RPATH "${ARMBROWSER_WPE_PREFIX}/lib")
endif()
