// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;
class QUrl;

// Запомненные решения о доступе сайтов к камере, микрофону и экрану
// (как «Запомнить это решение» в Firefox). Хранятся в файле состояния
// KConfig, группа [SitePermissions]: ключ «сайт|вид», значение true/false.
class SitePermissions : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // [{ site, camera, microphone, display, autoplay, keepActive }], где
    // значение вида: 1 — разрешено, 0 — запрещено, -1 — спрашивать; autoplay —
    // значение Autoplay или -1 (по умолчанию: без звука); keepActive — bool.
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)

public:
    enum Decision { Ask = -1, Deny = 0, Allow = 1 };
    Q_ENUM(Decision)

    static SitePermissions* instance();
    static SitePermissions* create(QQmlEngine*, QJSEngine*);

    // Сайт для решений — источник страницы: https://corp.express.
    static QString siteFor(const QUrl& url);

    Decision decision(const QString& site, const QString& kind) const;
    void remember(const QString& site, const QString& kind, bool allow);
    // Разрешён ли сайту хоть один вид захвата (для списка устройств).
    bool anyAllowed(const QString& site) const;

    QVariantList entries() const;
    Q_INVOKABLE void forget(const QString& site);

    // Автовоспроизведение видео и звука на сайте (как в Firefox).
    enum Autoplay { AutoplayAllow = 0, AutoplayWithoutSound = 1, AutoplayDeny = 2 };
    Q_ENUM(Autoplay)
    Q_INVOKABLE int autoplay(const QUrl& url) const;
    Q_INVOKABLE void setAutoplay(const QUrl& url, int policy);

    // «Не усыплять»: вкладки сайта не замораживаются и не выгружаются в
    // фоне (как «Всегда держать активными» в Chrome). Нужно мессенджерам,
    // которые теряют вход, если долго простоят замороженными.
    Q_INVOKABLE bool keepActive(const QUrl& url) const;
    Q_INVOKABLE void setKeepActive(const QUrl& url, bool keep);

Q_SIGNALS:
    void changed();

private:
    explicit SitePermissions(QObject* parent = nullptr);
};
