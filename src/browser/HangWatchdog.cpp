// SPDX-License-Identifier: GPL-3.0-or-later
#include "HangWatchdog.h"

#include <QDateTime>
#include <QDir>
#include <QFile>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <spawn.h>
#include <unistd.h>
#include <vector>

extern char** environ;

namespace {

constexpr qint64 kHangMs = 15000;
constexpr qint64 kNoRepeatSecs = 120;
const char kRestartEnv[] = "ARMBROWSER_RESTARTED_AFTER_HANG";

qint64 nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

QByteArray readSmall(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.read(256).trimmed();
}

} // namespace

HangWatchdog::HangWatchdog(QObject* parent)
    : QObject(parent)
    , m_lastBeat(nowMs())
{
    if (qEnvironmentVariableIntValue("ARMBROWSER_NO_WATCHDOG"))
        return;
    m_heartbeat.setInterval(1000);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] { m_lastBeat = nowMs(); });
    m_heartbeat.start();
    m_thread = std::thread([this] { run(); });
}

HangWatchdog::~HangWatchdog()
{
    m_stop = true;
    if (m_thread.joinable())
        m_thread.join();
}

bool HangWatchdog::restartedAfterHang()
{
    return qEnvironmentVariableIsSet(kRestartEnv);
}

void HangWatchdog::run()
{
    qint64 lastCheck = nowMs();
    while (!m_stop) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        const qint64 now = nowMs();
        // Сам сторож долго не просыпался — значит, стоял весь процесс
        // (SIGSTOP, отладчик), а не только окно: начинаем отсчёт заново.
        if (now - lastCheck > 3000)
            m_lastBeat = now;
        lastCheck = now;
        const qint64 silent = now - m_lastBeat;
        if (silent > kHangMs) {
            reportAndRestart(silent);
            return;
        }
    }
}

void HangWatchdog::reportAndRestart(qint64 silentMs)
{
    // Где стоят потоки: по wchan видно, ждёт ли поток драйвер GPU
    // (dma_fence_*, ww_mutex_*, panthor_*) или что-то своё.
    fprintf(stderr, "armbrowser: окно не отвечает %lld с, потоки процесса:\n", silentMs / 1000);
    const QDir tasks(QStringLiteral("/proc/self/task"));
    for (const QString& tid : tasks.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString base = tasks.filePath(tid);
        const QByteArray stat = readSmall(base + QStringLiteral("/stat"));
        const int close = stat.lastIndexOf(')');
        const char state = close > 0 && close + 2 < stat.size() ? stat.at(close + 2) : '?';
        fprintf(stderr, "armbrowser:   %s %-16s %c %s\n", qPrintable(tid),
            readSmall(base + QStringLiteral("/comm")).constData(), state,
            readSmall(base + QStringLiteral("/wchan")).constData());
    }

    const qint64 previous = qEnvironmentVariableIntValue(kRestartEnv);
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (previous > 0 && now - previous < kNoRepeatSecs) {
        fprintf(stderr, "armbrowser: перезапуск был меньше двух минут назад, повторно не перезапускаю\n");
        return;
    }

    // Новый экземпляр — тот же исполняемый файл, без адресов: вкладки он
    // возьмёт из сохранённого сеанса.
    char exe[4096];
    const ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (len <= 0) {
        fprintf(stderr, "armbrowser: не удалось определить путь к программе\n");
        return;
    }
    exe[len] = '\0';

    std::vector<QByteArray> envStorage;
    for (char** e = environ; *e; ++e) {
        if (qstrncmp(*e, kRestartEnv, sizeof(kRestartEnv) - 1) != 0)
            envStorage.emplace_back(*e);
    }
    envStorage.emplace_back(QByteArray(kRestartEnv) + '=' + QByteArray::number(now));
    std::vector<char*> envp;
    for (QByteArray& e : envStorage)
        envp.push_back(e.data());
    envp.push_back(nullptr);
    char* argv[] = { exe, nullptr };

    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK);
    sigset_t none;
    sigemptyset(&none);
    posix_spawnattr_setsigmask(&attr, &none);
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, exe, nullptr, &attr, argv, envp.data());
    posix_spawnattr_destroy(&attr);
    if (rc != 0) {
        fprintf(stderr, "armbrowser: не удалось запустить браузер заново (%d)\n", rc);
        return;
    }
    fprintf(stderr, "armbrowser: запущен новый экземпляр (pid %d), зависший завершается\n", int(pid));
    fflush(stderr);
    kill(getpid(), SIGKILL);
}
