// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;

// Общая основа истории и закладок: список адресов с заголовками, который
// хранится в JSON-файле и сохраняется с задержкой (запись на диск не на
// каждый переход).
class UrlListModel : public QAbstractListModel {
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role { UrlRole = Qt::UserRole + 1, TitleRole, LastVisitRole, VisitCountRole, IconRole, CustomTitleRole };

    struct Entry {
        QUrl url;
        QString title;
        QDateTime lastVisit;
        int visitCount = 0;
        // Свой значок закладки: имя значка темы или путь к файлу; пусто —
        // значок сайта.
        QString icon;
    };

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Подходящие записи для адресной строки: [{url, title}], лучшие первыми.
    QList<Entry> match(const QString& text, int limit) const;
    // То же для QML: [{url, title}].
    Q_INVOKABLE QVariantList search(const QString& text, int limit = 200) const;
    Q_INVOKABLE void remove(int index);
    Q_INVOKABLE void clear();

Q_SIGNALS:
    void countChanged();

protected:
    UrlListModel(const QString& fileName, QObject* parent);
    int indexOf(const QUrl& url) const;
    void scheduleSave();
    void load();
    void save();

    QList<Entry> m_entries;

private:
    QString m_path;
    QTimer m_saveTimer;
};

// История посещений: последние 5000 адресов.
class History : public UrlListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    static History* instance();
    static History* create(QQmlEngine*, QJSEngine*);

    // Страница загрузилась (или сменила заголовок).
    Q_INVOKABLE void addVisit(const QUrl& url, const QString& title);
    // Подсказки адресной строки: закладки, затем история.
    Q_INVOKABLE QVariantList suggestions(const QString& text, int limit = 8) const;

private:
    explicit History(QObject* parent = nullptr);
};

class Bookmarks : public UrlListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    // Меняется при каждом изменении списка: для привязок isBookmarked().
    Q_PROPERTY(int revision READ revision NOTIFY countChanged)

public:
    static Bookmarks* instance();
    static Bookmarks* create(QQmlEngine*, QJSEngine*);

    int revision() const { return m_revision; }
    Q_INVOKABLE bool isBookmarked(const QUrl& url) const;
    Q_INVOKABLE void toggle(const QUrl& url, const QString& title);
    // Изменить закладку: название, адрес и значок ("" — значок сайта).
    Q_INVOKABLE void update(int index, const QString& title, const QUrl& url, const QString& icon);

private:
    explicit Bookmarks(QObject* parent = nullptr);
    int m_revision = 0;
};
