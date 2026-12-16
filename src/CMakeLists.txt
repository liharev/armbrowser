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
    SOURCES
        webview/GRef.h
        webview/ArmDisplayQt.h webview/ArmDisplayQt.cpp
        webview/ArmViewQt.h webview/ArmViewQt.cpp
        webview/ArmWebView.h webview/ArmWebView.cpp
        webview/WebEngine.h webview/WebEngine.cpp
        browser/TabModel.h browser/TabModel.cpp
        browser/UrlUtils.h browser/UrlUtils.cpp
)

target_include_directories(armbrowser PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(armbrowser PRIVATE
    ARMBROWSER_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)
# GObject-сигналы и G_DEFINE_TYPE несовместимы с ключевыми словами Qt
# (signals/slots), поэтому используются только Q_SIGNALS/Q_SLOTS.

target_link_libraries(armbrowser PRIVATE
    Qt6::Core Qt6::Gui Qt6::GuiPrivate Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Widgets Qt6::OpenGL
    KF6::CoreAddons KF6::I18n KF6::ConfigCore
    PkgConfig::WPE PkgConfig::EPOXY
)

# Библиотеки движка лежат вне стандартных путей.
set_target_properties(armbrowser PROPERTIES
    INSTALL_RPATH "${ARMBROWSER_WPE_PREFIX}/lib"
    BUILD_RPATH "${ARMBROWSER_WPE_PREFIX}/lib"
)

install(TARGETS armbrowser ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(FILES org.armbrowser.ArmBrowser.desktop DESTINATION ${KDE_INSTALL_APPDIR})
