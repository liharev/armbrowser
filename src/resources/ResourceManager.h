// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CgroupScope.h"
#include "browser/TabModel.h"

#include <QAtomicInt>
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;

// Бюджет ресурсов браузера, индикатор загрузки и политика вкладок.
//
// Бюджет пересчитывается раз в секунду:
//   память  = min(потолок из настроек, занято браузером + доступно в системе − резерв)
//   CPU     = квота ядер из настроек
// Когда бюджета не хватает, сначала уступают фоновые вкладки (низкий вес CPU,
// заморозка, выгрузка), активная вкладка не трогается никогда.
class ResourceManager : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Resources)
    QML_SINGLETON

    Q_PROPERTY(TabModel* tabModel READ tabModel WRITE setTabModel NOTIFY tabModelChanged)

    // Сводный показатель для индикатора: процент использования бюджета по
    // самому загруженному ресурсу.
    Q_PROPERTY(int load READ load NOTIFY statsChanged)
    Q_PROPERTY(Level level READ level NOTIFY statsChanged)

    Q_PROPERTY(qreal memoryUsed READ memoryUsed NOTIFY statsChanged)     // байты
    Q_PROPERTY(qreal memoryBudget READ memoryBudget NOTIFY statsChanged) // байты
    Q_PROPERTY(qreal memoryCap READ memoryCap NOTIFY statsChanged)       // потолок из настроек
    Q_PROPERTY(qreal gpuMemory READ gpuMemory NOTIFY statsChanged)       // буферы GPU, байты (-1 — неизвестно)
    Q_PROPERTY(qreal cpuCoresUsed READ cpuCoresUsed NOTIFY statsChanged)
    Q_PROPERTY(int cpuCores READ cpuCores WRITE setCpuCores NOTIFY settingsChanged)
    // Быстрые ядра — открытой вкладке и интерфейсу, медленные — фоновым
    // вкладкам. На процессоре с одинаковыми ядрами медленных нет (0).
    Q_PROPERTY(int bigCores READ bigCores WRITE setBigCores NOTIFY settingsChanged)
    Q_PROPERTY(int littleCores READ littleCores WRITE setLittleCores NOTIFY settingsChanged)
    Q_PROPERTY(int bigCoresAvailable READ bigCoresAvailable CONSTANT)
    Q_PROPERTY(int littleCoresAvailable READ littleCoresAvailable CONSTANT)
    Q_PROPERTY(int gpuLoad READ gpuLoad NOTIFY statsChanged)             // % (-1 — неизвестно)
    Q_PROPERTY(bool gpuLoadIsBrowserOnly READ gpuLoadIsBrowserOnly NOTIFY statsChanged)
    Q_PROPERTY(qreal memoryPressure READ memoryPressure NOTIFY statsChanged) // PSI some avg10, %
    // Разбивка занятой памяти и состояние системы.
    Q_PROPERTY(qreal pagesMemory READ pagesMemory NOTIFY statsChanged)
    Q_PROPERTY(qreal uiMemory READ uiMemory NOTIFY statsChanged)
    Q_PROPERTY(qreal systemAvailable READ systemAvailable NOTIFY statsChanged)
    Q_PROPERTY(bool systemMemoryLow READ systemMemoryLow NOTIFY statsChanged)
    Q_PROPERTY(qreal cpuPressure READ cpuPressure NOTIFY statsChanged)
    Q_PROPERTY(bool cgroupsActive READ cgroupsActive CONSTANT)
    Q_PROPERTY(QString cgroupsError READ cgroupsError CONSTANT)
    Q_PROPERTY(QVariantList tabStats READ tabStats NOTIFY statsChanged)

    Q_PROPERTY(int memoryBudgetPercent READ memoryBudgetPercent WRITE setMemoryBudgetPercent NOTIFY settingsChanged)
    Q_PROPERTY(int freezeAfterMinutes READ freezeAfterMinutes WRITE setFreezeAfterMinutes NOTIFY settingsChanged)
    Q_PROPERTY(int unloadAfterMinutes READ unloadAfterMinutes WRITE setUnloadAfterMinutes NOTIFY settingsChanged)

public:
    enum Level { Normal, Warning, Critical };
    Q_ENUM(Level)

    static ResourceManager* instance();
    static ResourceManager* create(QQmlEngine*, QJSEngine*);

    // Создаёт scope cgroup. Вызывать в main() до создания процессов WebKit.
    void initialize();

    TabModel* tabModel() const { return m_tabs; }
    void setTabModel(TabModel*);

    int load() const { return m_load; }
    Level level() const { return m_level; }
    qreal memoryUsed() const { return qreal(m_memoryUsed); }
    qreal memoryBudget() const { return qreal(m_memoryBudget); }
    qreal memoryCap() const { return qreal(memoryCapBytes()); }
    qreal gpuMemory() const { return m_gpuMemory; }
    qreal cpuCoresUsed() const { return m_cpuCoresUsed; }
    int gpuLoad() const { return m_gpuLoad; }
    bool gpuLoadIsBrowserOnly() const { return m_gpuBrowserOnly; }
    qreal memoryPressure() const { return m_memoryPressure; }
    qreal pagesMemory() const { return qreal(m_pagesMemory); }
    qreal uiMemory() const { return qreal(m_uiMemory); }
    qreal systemAvailable() const { return qreal(m_systemAvailable); }
    bool systemMemoryLow() const { return m_systemMemoryLow; }
    qreal cpuPressure() const { return m_cpuPressure; }
    bool cgroupsActive() const { return m_cgroup.isActive(); }
    QString cgroupsError() const { return m_cgroup.lastError(); }
    QVariantList tabStats() const { return m_tabStats; }

    int memoryBudgetPercent() const { return m_memoryBudgetPercent; }
    void setMemoryBudgetPercent(int);
    int cpuCores() const { return m_cpuCores; }
    // Вкладку только что разморозили: её память подкачивается обратно, и
    // несколько секунд она может не отвечать — это не зависание.
    Q_INVOKABLE bool recentlyThawed(int uid) const;
    void setCpuCores(int);
    int bigCores() const { return m_bigCores; }
    void setBigCores(int);
    int littleCores() const { return m_littleCores; }
    void setLittleCores(int);
    int bigCoresAvailable() const;
    int littleCoresAvailable() const;
    int freezeAfterMinutes() const { return m_freezeAfterMinutes; }
    void setFreezeAfterMinutes(int);
    int unloadAfterMinutes() const { return m_unloadAfterMinutes; }
    void setUnloadAfterMinutes(int);

    // Страница сообщила, в каком процессе она работает (см. extension).
    Q_INVOKABLE void registerTabProcess(int uid, uint nsPid, quint64 startTime);

    // Проверка перед открытием новой вкладки. Возвращает:
    //   allowed   — хватает ли бюджета
    //   estimate  — ожидаемое потребление новой вкладки, байты
    //   available — свободно в бюджете (с запасом), байты
    //   freeable  — сколько освободит выгрузка неактивных вкладок, байты
    //   unloadCount — сколько вкладок для этого нужно выгрузить
    Q_INVOKABLE QVariantMap checkNewTab(const QUrl& url) const;
    // Выгружает самые давно неиспользуемые вкладки, пока не освободится bytes.
    Q_INVOKABLE int unloadToFit(qreal bytes);

    Q_INVOKABLE void freezeTab(int index);
    Q_INVOKABLE void unloadTab(int index);
    // Активная страница не отвечает: возможно, WebKit открыл её в уже
    // существующем процессе того же сайта, который заморожен вместе с
    // фоновой вкладкой (браузер узнаёт процесс страницы только после её
    // создания, а замороженный процесс не может о себе сообщить). Размораживаем
    // всё и минуту ничего не замораживаем — за это время страница сообщит
    // свой процесс.
    Q_INVOKABLE void thawAll(const QString& reason);

Q_SIGNALS:
    void tabModelChanged();
    void statsChanged();
    void settingsChanged();
    // Активная вкладка не помещается в бюджет даже после выгрузки фоновых.
    void budgetExceeded();

private:
    explicit ResourceManager(QObject* parent = nullptr);

    struct Group {
        QString name;      // имя подгруппы cgroup (web-<pid>)
        int pid = 0;       // pid процесса страницы снаружи песочницы
        QSet<int> uids;    // вкладки, которые обслуживает процесс
        bool frozen = false;
        int weight = 0;
        int cpuSet = -1; // к каким ядрам привязан: CpuSet, -1 — ещё не привязан
        QDateTime thawedAt; // когда последний раз разморожен
        quint64 lastCpuUsec = 0;
        quint64 memory = 0;
        double cpuCores = 0;
        QDateTime lastReclaim;
    };

    struct TabSession {
        QString host;
        quint64 peak = 0;
    };

    void tick();
    void sampleSystem(double dtSec);
    void sampleGroups(double dtSec);
    void applyPolicy();
    enum CpuSet { ForegroundCpus, BackgroundCpus, AllCpus };
    void setGroupCpus(Group&, CpuSet);
    QList<int> cpusFor(CpuSet) const;
    void applyCpuSettings();
    void pinBrowserProcesses();
    void updateTabStats();
    void computeLoad();

    void setGroupFrozen(Group&, bool frozen);
    void reclaimFrozen(Group&);
    void debugDump(quint64 available) const;
    void thawTab(int uid);
    void releaseTab(int uid);
    Group* groupForUid(int uid);
    quint64 tabMemory(int uid) const;
    quint64 estimateFor(const QUrl& url) const;
    void commitSession(int uid);
    void loadSettings();
    void saveSettings();
    CgroupScope::Limits limits() const;
    quint64 memoryCapBytes() const;

    CgroupScope m_cgroup;
    QPointer<TabModel> m_tabs;
    QTimer m_timer;
    QDateTime m_lastTick;
    int m_tickCount = 0;

    QHash<int, Group> m_groups;     // pid -> группа
    QSet<int> m_manualFrozen;       // uid вкладок, замороженных вручную
    QHash<int, int> m_uidToPid;     // вкладка -> pid процесса
    QHash<int, TabSession> m_sessions;
    QHash<QString, quint64> m_pageCost; // хост -> типичное потребление
    QDateTime m_lastForcedUnload;
    QDateTime m_noFreezeUntil;      // после thawAll заморозка приостановлена
    // Идёт фоновое вытеснение памяти замороженной вкладки в swap.
    QAtomicInt m_reclaimRunning { 0 };

    quint64 m_totalRam = 0;
    quint64 m_memoryUsed = 0;
    quint64 m_memoryBudget = 0;
    quint64 m_systemAvailable = 0;
    quint64 m_pagesMemory = 0;
    quint64 m_uiMemory = 0;
    bool m_systemMemoryLow = false;
    double m_systemMemoryPressure = 0; // PSI всей системы, some avg10, %
    quint64 m_swapTotal = 0;
    quint64 m_swapFree = 0;
    quint64 m_lastBrowserCpuUsec = 0;
    double m_cpuCoresUsed = 0;
    qreal m_gpuMemory = -1;
    int m_gpuLoad = -1;
    bool m_gpuBrowserOnly = false;
    QHash<QString, quint64> m_lastGpuEngineNs;
    qreal m_memoryPressure = 0;
    qreal m_cpuPressure = 0;
    int m_load = 0;
    Level m_level = Normal;
    QVariantList m_tabStats;

    int m_memoryBudgetPercent = 40;
    int m_cpuCores = 6;   // всего ядер у браузера (для доли загрузки)
    int m_bigCores = 0;
    int m_littleCores = 0;
    int m_freezeAfterMinutes = 5;
    int m_unloadAfterMinutes = 30;
    quint64 m_systemReserve = 800ull << 20;
};
