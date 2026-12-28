// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "webview/GRef.h"

#include <QAbstractListModel>
#include <QDateTime>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <wpe/webkit.h>

class QJSEngine;
class QQmlEngine;

// Загрузки текущего сеанса. Файлы сохраняются в стандартный каталог
// загрузок (XDG_DOWNLOAD_DIR) без вопросов, как в большинстве браузеров;
// имя дополняется номером, если такой файл уже есть.
class DownloadModel : public QAbstractListModel {
    Q_OBJECT
    QML_NAMED_ELEMENT(Downloads)
    QML_SINGLETON

    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY activeChanged)
    // Общий прогресс активных загрузок, 0..1.
    Q_PROPERTY(double progress READ progress NOTIFY activeChanged)

public:
    enum State { InProgress, Finished, Failed, Cancelled };
    Q_ENUM(State)

    enum Role {
        FileNameRole = Qt::UserRole + 1,
        PathRole,
        SourceRole,
        StateRole,
        ProgressRole,
        ReceivedRole,
        TotalRole,
        ErrorRole,
    };

    static DownloadModel* instance();
    static DownloadModel* create(QQmlEngine*, QJSEngine*);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int activeCount() const;
    double progress() const;

    // Вызывается из WebEngine для каждой новой загрузки сетевой сессии.
    void add(WebKitDownload* download);
    // PDF для окна просмотра: сохраняется в кэш, в списке загрузок не
    // показывается; по готовности — pdfReady.
    void addForViewing(WebKitDownload* download, bool printNow);

    Q_INVOKABLE void cancel(int index);
    Q_INVOKABLE void open(int index);
    Q_INVOKABLE void openFolder(int index);
    Q_INVOKABLE void remove(int index);
    Q_INVOKABLE void clearInactive();
    Q_INVOKABLE void openDownloadsFolder();

Q_SIGNALS:
    void countChanged();
    void activeChanged();
    // Новая загрузка началась: QML показывает кнопку загрузок.
    void started(const QString& fileName);
    // PDF от сайта загружен: открыть окно просмотра (printNow — сразу
    // показать диалог печати: PDF пришёл в скрытый фрейм для печати).
    void pdfReady(const QString& path, const QString& title, bool printNow);

private:
    explicit DownloadModel(QObject* parent = nullptr);

    struct Item {
        GRef<WebKitDownload> download;
        QString fileName;
        QString path;
        QUrl source;
        State state = InProgress;
        double progress = 0;
        quint64 received = 0;
        quint64 total = 0;
        QString error;
    };

    int indexOf(WebKitDownload*) const;
    // Завершённые загрузки (последние 50) хранятся между запусками.
    void load();
    void save() const;
    void changed(int row);
    static QString uniquePath(const QString& dir, const QString& fileName);

    static gboolean onDecideDestination(WebKitDownload*, const char* suggested, DownloadModel*);
    static void onProgress(WebKitDownload*, GParamSpec*, DownloadModel*);
    static void onFinished(WebKitDownload*, DownloadModel*);
    static void onFailed(WebKitDownload*, GError*, DownloadModel*);

    QList<Item> m_items;
};
