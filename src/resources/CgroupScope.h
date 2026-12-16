// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QString>
#include <optional>

// Делегированная браузеру ветка cgroup v2.
//
//   app-armbrowser-<pid>.scope   ← MemoryHigh, квота и вес CPU всего браузера
//    ├─ ui                       ← интерфейс, сетевой и GPU-процессы WebKit
//    └─ web-<pid>                ← процесс страницы (одна или несколько связанных вкладок)
//
// Scope создаётся через systemd --user (StartTransientUnit, Delegate=yes):
// внутри делегированной ветки браузер сам управляет подгруппами.
class CgroupScope {
public:
    struct Limits {
        quint64 memoryHighBytes = 0; // 0 — без ограничения
        int cpuCores = 0;            // 0 — без квоты
        int cpuWeight = 50;          // вес относительно других приложений (по умолчанию у них 100)
    };

    struct Pressure {
        double someAvg10 = 0; // % времени, когда хотя бы один процесс ждал ресурс
        double fullAvg10 = 0; // % времени, когда ждали все
    };

    // Переносит текущий процесс в новый scope. Вызывать до запуска процессов WebKit.
    bool setup(const Limits& limits);
    bool isActive() const { return !m_root.isEmpty(); }
    QString rootPath() const { return m_root; }
    QString lastError() const { return m_error; }

    // Лимиты можно менять на ходу (настройки).
    void applyLimits(const Limits& limits);

    // Группа для процесса страницы; создаётся при первом обращении.
    QString ensureGroup(const QString& name);
    bool moveProcess(const QString& group, int pid);
    bool setCpuWeight(const QString& group, int weight);
    bool setFrozen(const QString& group, bool frozen);
    // Просит ядро вытеснить до bytes памяти группы в swap (zram, затем
    // файл подкачки на SSD). Работает и с замороженной группой.
    bool reclaim(const QString& group, quint64 bytes);
    bool isPopulated(const QString& group) const;
    bool removeGroup(const QString& group);

    // Статистика. Пустое имя группы — весь браузер.
    std::optional<quint64> memoryCurrent(const QString& group = QString()) const;
    QHash<QByteArray, quint64> memoryStat(const QString& group = QString()) const;
    std::optional<quint64> swapCurrent(const QString& group = QString()) const;
    std::optional<quint64> cpuUsageUsec(const QString& group = QString()) const;
    Pressure pressure(const char* resource, const QString& group = QString()) const;
    QList<int> processes(const QString& group = QString(), bool recursive = true) const;

    // Чтение из /proc/self/cgroup: путь относительно /sys/fs/cgroup.
    static QString currentCgroup();

private:
    QString path(const QString& group) const;
    bool startTransientScope(const Limits& limits);

    QString m_root;
    QString m_error;
};
