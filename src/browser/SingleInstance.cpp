// SPDX-License-Identifier: GPL-3.0-or-later
#include "SingleInstance.h"
#include "HangWatchdog.h"

#include <QThread>

#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDir>
#include <QStandardPaths>
#include <QVariant>

static const QLatin1String kBaseService("org.armbrowser.ArmBrowser");
static const QLatin1String kObjectPath("/org/armbrowser/ArmBrowser");

// Имя на шине зависит от профиля: экземпляр с другим каталогом данных
// (XDG_DATA_HOME для отладки) работает сам по себе.
static QString serviceName()
{
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const QString standard = QDir::homePath() + QLatin1String("/.local/share/armbrowser");
    if (QDir::cleanPath(data) == QDir::cleanPath(standard))
        return kBaseService;
    const QByteArray hash = QCryptographicHash::hash(data.toUtf8(), QCryptographicHash::Sha1).toHex().left(12);
    return kBaseService + QLatin1String(".p") + QString::fromLatin1(hash);
}

SingleInstance::SingleInstance(QObject* parent)
    : QObject(parent)
    , m_service(serviceName())
{
}

bool SingleInstance::registerOrForward(const QStringList& urls)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return true; // без шины — как раньше, отдельным процессом
    // После перезапуска сторожем зависаний имя на шине ещё может держать
    // завершающийся старый процесс: ждём его, а не передаём ему адреса.
    const int attempts = HangWatchdog::restartedAfterHang() ? 60 : 1;
    for (int i = 0; i < attempts; ++i) {
        if (bus.registerService(m_service)) {
            bus.registerObject(kObjectPath, this, QDBusConnection::ExportScriptableSlots);
            return true;
        }
        if (i + 1 < attempts)
            QThread::msleep(500);
    }
    if (HangWatchdog::restartedAfterHang())
        return true; // старый процесс так и не завершился: открываем окно сами
    // Уже запущен: отдаём адреса и токен активации окна (Wayland не даёт
    // программе самой выйти на передний план без токена от того, кто её
    // запустил).
    QDBusMessage call = QDBusMessage::createMethodCall(m_service, kObjectPath, kBaseService, QStringLiteral("OpenUrls"));
    call << urls << qEnvironmentVariable("XDG_ACTIVATION_TOKEN");
    const QDBusMessage reply = bus.call(call, QDBus::Block, 5000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        // Запущенный браузер не отвечает: лучше открыть окно, чем потерять
        // ссылку.
        qWarning("Не удалось передать адреса запущенному браузеру: %s", qPrintable(reply.errorMessage()));
        return true;
    }
    return false;
}

void SingleInstance::setTarget(QObject* window)
{
    m_target = window;
    if (m_target && !m_pending.isEmpty()) {
        const QStringList urls = std::exchange(m_pending, {});
        QMetaObject::invokeMethod(m_target, "openExternalUrls", Q_ARG(QVariant, QVariant(urls)));
    }
}

void SingleInstance::OpenUrls(const QStringList& urls, const QString& activationToken)
{
    // Qt на Wayland берёт токен активации из окружения при requestActivate().
    if (!activationToken.isEmpty())
        qputenv("XDG_ACTIVATION_TOKEN", activationToken.toUtf8());
    if (!m_target) {
        m_pending << urls;
        return;
    }
    QMetaObject::invokeMethod(m_target, "openExternalUrls", Q_ARG(QVariant, QVariant(urls)));
}
