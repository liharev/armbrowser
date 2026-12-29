// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;

// Как представляться отдельным сайтам: браузер, тип устройства, система.
//
// Правило сайта действует на сам сайт и его поддомены: и на скрипты
// страницы (navigator.userAgent, platform, vendor, maxTouchPoints —
// пользовательский скрипт), и на заголовок User-Agent её запросов (его
// подставляет расширение веб-процесса). Остальные сайты видят строку из
// «Настройки → Сеть».
//
// Встроенные правила (Яндекс и Google Документы — печать; Telegram —
// цветные эмодзи) видны в списке, их можно изменить или удалить и вернуть.
class SiteIdentity : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // [{ host, browser, device, system, builtin, summary, userAgent }]
    Q_PROPERTY(QVariantList rules READ rules NOTIFY changed)
    // Есть удалённые или изменённые встроенные правила.
    Q_PROPERTY(bool builtinsChanged READ builtinsChanged NOTIFY changed)

public:
    // Значения хранятся числами: новые — только в конец.
    enum Browser { WebKit, Safari, Chrome, Firefox, Yandex };
    Q_ENUM(Browser)
    enum Device { Desktop, Tablet, Phone };
    Q_ENUM(Device)
    enum System { Linux, Windows, MacOS, Android, IOS };
    Q_ENUM(System)

    struct Identity {
        QString userAgent;
        QString platform;
        QString vendor;
        int maxTouchPoints = 0;
    };
    struct Rule {
        QString host;
        Browser browser = WebKit;
        Device device = Desktop;
        System system = Linux;
        bool builtin = false;
    };

    static SiteIdentity* instance();
    static SiteIdentity* create(QQmlEngine*, QJSEngine*);

    QVariantList rules() const;
    bool builtinsChanged() const;
    // Действующие правила (с учётом изменённых и удалённых встроенных).
    QList<Rule> effectiveRules() const;
    static Identity identityFor(Browser, Device, System);
    // Строка User-Agent правила для узла (сам узел или ближайший
    // родительский домен с правилом); пусто — правила нет.
    QString userAgentForHost(const QString& host) const;

    Q_INVOKABLE void setRule(const QString& host, int browser, int device, int system);
    Q_INVOKABLE void removeRule(const QString& host);
    Q_INVOKABLE void restoreBuiltins();
    // «https://www.Example.ru/путь» → «example.ru»; пусто — не адрес.
    Q_INVOKABLE QString normalizeHost(const QString& input) const;
    Q_INVOKABLE QString userAgentFor(int browser, int device, int system) const;
    Q_INVOKABLE QString summaryFor(int browser, int device, int system) const;

Q_SIGNALS:
    void changed();

private:
    explicit SiteIdentity(QObject* parent = nullptr);
    void save() const;

    static QList<Rule> builtinRules();
    // Свои правила и изменения встроенных: host → правило; удалённые
    // встроенные — в m_removed.
    QList<Rule> m_custom;
    QStringList m_removed;
};
