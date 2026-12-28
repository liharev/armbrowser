// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

// Разбор того, что пользователь ввёл в адресную строку.
class UrlUtils : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString searchTemplate READ searchTemplate WRITE setSearchTemplate NOTIFY searchTemplateChanged)
public:
    explicit UrlUtils(QObject* parent = nullptr);

    // Адрес, если ввод похож на адрес, иначе — поисковый запрос.
    Q_INVOKABLE QUrl fromUserInput(const QString& input) const;
    // То же для адресной строки: ввод в неверной раскладке исправляется
    // (LayoutFix), сам текст в строке остаётся как есть.
    Q_INVOKABLE QUrl fromAddressBarInput(const QString& input) const;
    // Короткая форма адреса для показа в строке (без https://, без завершающего /).
    Q_INVOKABLE QString displayString(const QUrl& url) const;
    // Копирование текста (адреса ссылки, изображения) в буфер обмена.
    Q_INVOKABLE void copyToClipboard(const QString& text) const;

    QString searchTemplate() const { return m_searchTemplate; }
    void setSearchTemplate(const QString&);

    static bool looksLikeAddress(const QString& input);
    // Для журнала: только схема и сайт («https docs.example.ru», «blob
    // docs.example.ru»), без пути и параметров адреса.
    static QString originForLog(const QString& uri);

Q_SIGNALS:
    void searchTemplateChanged();

private:
    QString m_searchTemplate;
};
