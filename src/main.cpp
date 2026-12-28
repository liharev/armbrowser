// SPDX-License-Identifier: GPL-3.0-or-later
#include "adblock/AdBlocker.h"
#include "browser/AppSettings.h"
#include "browser/HangWatchdog.h"
#include "browser/WindowState.h"
#include "browser/SingleInstance.h"
#include "resources/ResourceManager.h"

#include <KAboutData>
#include <KLocalizedContext>
#include <KLocalizedString>

#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QThread>
#include <QTimer>
#include <QUrl>

int main(int argc, char* argv[])
{
    // Страницы WPE отдаются как dmabuf и привязываются к GL-текстурам,
    // поэтому сцене Qt Quick нужен OpenGL (GLES на Mali-G610).
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);

    QApplication app(argc, argv);
    // Переводы самой Qt — для стандартных диалогов (печать, выбор файла).
    QTranslator qtTranslator;
    if (qtTranslator.load(QLocale(), QStringLiteral("qtbase"), QStringLiteral("_"), QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(&qtTranslator);
    KLocalizedString::setApplicationDomain("armbrowser");

    KAboutData about(QStringLiteral("armbrowser"),
        i18nc("@title", "ARM Browser"),
        QStringLiteral(ARMBROWSER_VERSION),
        i18n("Лёгкий браузер для Radxa ROCK 5T"),
        KAboutLicense::GPL_V3);
    about.setOrganizationDomain("armbrowser.local");
    about.setDesktopFileName(QStringLiteral("org.armbrowser.ArmBrowser"));
    KAboutData::setApplicationData(about);
    // Свой значок из hicolor; при запуске без установки — из ресурсов.
    QGuiApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("org.armbrowser.ArmBrowser"),
        QIcon(QStringLiteral(":/icons/org.armbrowser.ArmBrowser.svg"))));

    QStringList urls;
    for (int i = 1; i < argc; ++i)
        urls << QUrl::fromUserInput(QString::fromLocal8Bit(argv[i]), QDir::currentPath()).toString();

    // Браузер уже запущен — адреса открываются в нём (до cgroup и движка).
    SingleInstance instance;
    if (!instance.registerOrForward(urls))
        return 0;

    // Браузер переезжает в собственную cgroup до запуска процессов WebKit,
    // чтобы все они унаследовали лимиты.
    ResourceManager::instance()->initialize();
    // Фильтр рекламы загружается с диска асинхронно, обычно до первой страницы.
    AdBlocker::instance()->start();

    // Стиль Plasma: цвета, шрифты и тема берутся из настроек KDE.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));

    // Положение окна на Wayland запоминает KWin — по правилу окна.
    WindowState::instance()->ensureKWinPositionRule();

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextObject(new KLocalizedContext(&engine));

    engine.setInitialProperties({
        { QStringLiteral("startUrls"), urls },
        { QStringLiteral("frameless"), AppSettings::instance()->tabsInTitleBar() },
        { QStringLiteral("restartedAfterHang"), HangWatchdog::restartedAfterHang() },
    });

    engine.loadFromModule("org.armbrowser", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    instance.setTarget(engine.rootObjects().constFirst());
    // Сторож запускается после загрузки окна: долгий первый запуск — не зависание.
    HangWatchdog watchdog;
    // Проверка сторожа: ARMBROWSER_DEBUG_HANG=N — через N секунд главный
    // поток засыпает на минуту, как при зависании драйвера.
    if (const int hangAfter = qEnvironmentVariableIntValue("ARMBROWSER_DEBUG_HANG"); hangAfter > 0
        && !HangWatchdog::restartedAfterHang())
        QTimer::singleShot(hangAfter * 1000, [] { QThread::sleep(60); });
    return app.exec();
}
