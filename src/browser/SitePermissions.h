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

    // [{ site, camera, microphone, display }], где значение вида:
    // 1 — разрешено, 0 — запрещено, -1 — спрашивать.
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

Q_SIGNALS:
    void changed();

private:
    explicit SitePermissions(QObject* parent = nullptr);
};
