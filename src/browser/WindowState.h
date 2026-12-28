// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QTimer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;

// Размер и вид окна между запусками.
//
// Размер окна в обычном (не развёрнутом) виде и признак «развёрнуто»
// хранятся в KConfig (группа [WindowState]) и применяются при запуске.
// Положение окна на Wayland программа задать не может, его выбирает KWin.
// Поэтому браузер заводит себе правило окна KWin «Положение: запомнить»
// (видно в «Параметрах системы → Правила окон»): KWin сам запоминает,
// где окно закрыли, и открывает его там же.
class WindowState : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(int normalWidth READ normalWidth CONSTANT)
    Q_PROPERTY(int normalHeight READ normalHeight CONSTANT)
    Q_PROPERTY(bool maximized READ maximized CONSTANT)

public:
    static WindowState* instance();
    static WindowState* create(QQmlEngine*, QJSEngine*);

    // Сохранённые значения; 0 — сохранённых нет (размер по умолчанию).
    int normalWidth() const { return m_width; }
    int normalHeight() const { return m_height; }
    bool maximized() const { return m_maximized; }

    // Окно изменилось: размер в обычном виде и развёрнуто ли оно.
    Q_INVOKABLE void update(int normalWidth, int normalHeight, bool maximized);
    // Записать немедленно (при закрытии окна).
    Q_INVOKABLE void flush();

    // Полноэкранный режим без потери прочих состояний окна. showFullScreen()
    // снимает «развёрнуто», и после выхода окно возвращалось обычным;
    // здесь флаг полного экрана добавляется к текущим и потом снимается.
    Q_INVOKABLE void setFullscreen(QWindow* window, bool fullscreen);

    // Правило KWin, запоминающее положение окна (создаётся один раз).
    void ensureKWinPositionRule();

private:
    explicit WindowState(QObject* parent = nullptr);

    int m_width = 0;
    int m_height = 0;
    bool m_maximized = false;
    bool m_dirty = false;
    QTimer m_saveTimer;
};
