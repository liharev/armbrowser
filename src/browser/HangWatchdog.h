// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QTimer>

#include <atomic>
#include <thread>

// Сторож зависаний окна.
//
// Драйвер GPU (panthor в ядре vendor-rk35xx) иногда падает внутри ioctl
// процесса страницы и оставляет заблокированными общие с окном буферы.
// Поток отрисовки Qt ждёт их вечно, вместе с ним — главный поток; KWin
// показывает окно серым, помогает только принудительное закрытие.
//
// Главный поток раз в секунду отмечается. Если отметки нет 15 секунд, сторож
// пишет в журнал, где стоят потоки (состояние и wchan ядра), запускает новый
// экземпляр (он восстановит вкладки сеанса) и завершает зависший процесс.
// Повторно в течение двух минут после такого перезапуска не срабатывает.
class HangWatchdog : public QObject {
    Q_OBJECT

public:
    explicit HangWatchdog(QObject* parent = nullptr);
    ~HangWatchdog() override;

    // Этот процесс запущен сторожем после зависания прошлого.
    static bool restartedAfterHang();

private:
    void run();
    void reportAndRestart(qint64 silentMs);

    QTimer m_heartbeat;
    std::atomic<qint64> m_lastBeat;
    std::atomic<bool> m_stop { false };
    std::thread m_thread;
};
