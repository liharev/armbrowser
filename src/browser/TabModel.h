// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

class ArmWebView;
class WebViewHandle;

// Список вкладок. Страница вкладки (ArmWebView) создаётся в QML-делегате;
// модель хранит то, что должно пережить выгрузку страницы из памяти.
class TabModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_MOC_INCLUDE("webview/ArmWebView.h")
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentIndexChanged)
    Q_PROPERTY(ArmWebView* currentView READ currentView NOTIFY currentViewChanged)

public:
    enum Role {
        UidRole = Qt::UserRole + 1,
        TitleRole,
        UrlRole,
        InitialUrlRole,
        AdoptRole,
        LoadingRole,
        PlayingAudioRole,
        UnloadedRole,
        LastActiveRole,
    };
    Q_ENUM(Role)

    explicit TabModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int currentIndex() const { return m_current; }
    void setCurrentIndex(int index);
    ArmWebView* currentView() const;

    // Возвращает индекс новой вкладки.
    Q_INVOKABLE int openTab(const QUrl& url, bool background = false, int afterIndex = -1);
    Q_INVOKABLE int openAdoptedTab(WebViewHandle* handle, bool background, int afterIndex);
    // Вкладка без страницы: загрузится, когда её откроют.
    Q_INVOKABLE int openUnloadedTab(const QUrl& url, int afterIndex = -1);
    Q_INVOKABLE void closeTab(int index);
    Q_INVOKABLE void moveTab(int from, int to);

    // Делегат сообщает о своей странице и её состоянии.
    Q_INVOKABLE void attachView(int uid, ArmWebView* view);
    Q_INVOKABLE void detachView(int uid);
    Q_INVOKABLE void updateState(int uid, const QString& title, const QUrl& url, bool loading, bool playingAudio);

    Q_INVOKABLE void setUnloaded(int index, bool unloaded);
    // Адрес, который должна загрузить страница вкладки при создании:
    // последний адрес вкладки (после выгрузки или восстановления сеанса).
    // Читается из модели напрямую, а не из свойства делегата, которое
    // может обновиться позже.
    Q_INVOKABLE QUrl loadUrl(int uid) const;
    // Заголовок выгруженной вкладки, восстановленной из сеанса.
    Q_INVOKABLE void setTitle(int uid, const QString& title);

    // Сеанс: вкладки, их порядок и активная вкладка. Сохраняется с
    // задержкой при каждом изменении и при выходе.
    Q_INVOKABLE bool restoreSession();
    Q_INVOKABLE void saveSession() const;
    Q_INVOKABLE ArmWebView* viewAt(int index) const;
    Q_INVOKABLE int indexOfUid(int uid) const;

    struct Tab {
        int uid;
        QString title;
        QUrl url;
        QUrl initialUrl;
        QPointer<WebViewHandle> adopt;
        QPointer<ArmWebView> view;
        bool loading = false;
        bool playingAudio = false;
        bool unloaded = false;
        QDateTime lastActive;
        // Вкладка, из которой эта открыта и сразу показана (ссылка с
        // target=_blank, window.open, скачивание). Пока пользователь не ушёл
        // с новой вкладки, при её закрытии возвращаемся к открывшей — как в
        // Firefox; иначе выбирается соседняя справа.
        int openerUid = -1;
    };
    const Tab& tab(int index) const { return m_tabs.at(index); }

Q_SIGNALS:
    void countChanged();
    void currentIndexChanged();
    void currentViewChanged();
    void lastTabClosed();
    // Страница вкладки сейчас будет уничтожена (закрытие или выгрузка).
    void tabAboutToRelease(int uid);
    // Вкладка сейчас станет активной.
    void tabAboutToActivate(int uid);

private:
    int insertTab(Tab&& tab, bool background, int afterIndex);
    void scheduleSessionSave();

    QTimer m_sessionTimer;
    bool m_restoring = false;

    QList<Tab> m_tabs;
    int m_current = -1;
    int m_nextUid = 1;
};
