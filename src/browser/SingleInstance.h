// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>

// Один браузер на профиль. Первый запуск занимает имя на сессионной шине
// D-Bus; повторный (ссылка из другой программы, когда браузер — браузер по
// умолчанию) передаёт ему адреса и завершается. Иначе второй экземпляр
// открыл бы тот же профиль: две сессии затирали бы друг друга.
class SingleInstance : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.armbrowser.ArmBrowser")

public:
    explicit SingleInstance(QObject* parent = nullptr);

    // true — запускаться (этот процесс первый или запущенный не ответил);
    // false — адреса переданы уже запущенному браузеру.
    bool registerOrForward(const QStringList& urls);
    // Окно, которому передавать адреса (корневой объект QML).
    void setTarget(QObject* window);

public Q_SLOTS:
    Q_SCRIPTABLE void OpenUrls(const QStringList& urls, const QString& activationToken);

private:
    QString m_service;
    QPointer<QObject> m_target;
    QStringList m_pending;
};
