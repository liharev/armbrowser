// SPDX-License-Identifier: GPL-3.0-or-later
#include "ResourceManager.h"

#include "browser/SitePermissions.h"
#include "browser/TabModel.h"
#include "webview/ArmWebView.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMap>
#include <QQmlEngine>
#include <QThread>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <climits>
#include <functional>
#include <csignal>
#include <sched.h>
#include <unistd.h>

namespace {

constexpr quint64 MiB = 1024ull * 1024ull;
constexpr quint64 kDefaultPageCost = 200 * MiB; // незнакомый сайт
constexpr quint64 kBlankPageCost = 60 * MiB;    // пустая вкладка: минимальный веб-процесс
constexpr quint64 kMinBudget = 256 * MiB;
constexpr int kActiveWeight = 200;
constexpr int kBackgroundWeight = 20;
constexpr int kWarningLoad = 75;
constexpr int kCriticalLoad = 90;

QByteArray readFile(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

quint64 meminfoValue(const QByteArray& meminfo, const char* key)
{
    const QByteArray k = QByteArray(key) + ':';
    const int i = meminfo.indexOf(k);
    if (i < 0)
        return 0;
    const int end = meminfo.indexOf('\n', i);
    const QByteArray value = meminfo.mid(i + k.size(), end - i - k.size()).trimmed();
    return value.split(' ').first().toULongLong() * 1024; // кБ -> байты
}

// Время запуска процесса (поле 22 /proc/<pid>/stat) — одинаково во всех
// пространствах имён PID.
quint64 processStartTime(const QByteArray& stat)
{
    const int close = stat.lastIndexOf(')');
    if (close < 0)
        return 0;
    const QList<QByteArray> fields = stat.mid(close + 2).split(' ');
    // fields[0] — поле 3 (state), значит поле 22 — fields[19].
    return fields.size() > 19 ? fields.at(19).toULongLong() : 0;
}

QString gpuDevfreqLoadPath()
{
    const QDir dir(QStringLiteral("/sys/class/devfreq"));
    for (const QString& entry : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System)) {
        if (entry.contains(QLatin1String("gpu")))
            return dir.filePath(entry + QStringLiteral("/load"));
    }
    return {};
}

bool gpuProfilingEnabled()
{
    const QDir dir(QStringLiteral("/sys/bus/platform/drivers/panthor"));
    for (const QString& entry : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System)) {
        if (readFile(dir.filePath(entry + QStringLiteral("/profiling"))).trimmed() == "1")
            return true;
    }
    return false;
}

} // namespace

ResourceManager* ResourceManager::instance()
{
    static ResourceManager* manager = new ResourceManager(QCoreApplication::instance());
    return manager;
}

ResourceManager* ResourceManager::create(QQmlEngine*, QJSEngine*)
{
    auto* manager = instance();
    QQmlEngine::setObjectOwnership(manager, QQmlEngine::CppOwnership);
    return manager;
}

// Медленные ядра процессора: у RK3588 это четыре Cortex-A55 (0–3) при
// четырёх Cortex-A76 (4–7). Определяем по cpu_capacity, а без неё — по
// наибольшей частоте; на одинаковых ядрах набор пуст и ничего не меняется.
static const QList<int>& littleCpus()
{
    static const QList<int> cpus = [] {
        QMap<int, int> capacity;
        const int count = int(sysconf(_SC_NPROCESSORS_CONF));
        for (int cpu = 0; cpu < count; ++cpu) {
            const QString base = QStringLiteral("/sys/devices/system/cpu/cpu%1/").arg(cpu);
            QFile file(base + QStringLiteral("cpu_capacity"));
            if (!file.open(QIODevice::ReadOnly)) {
                file.setFileName(base + QStringLiteral("cpufreq/cpuinfo_max_freq"));
                if (!file.open(QIODevice::ReadOnly))
                    continue;
            }
            capacity.insert(cpu, file.readAll().trimmed().toInt());
        }
        QList<int> little;
        if (capacity.isEmpty())
            return little;
        int low = INT_MAX, high = 0;
        for (int value : std::as_const(capacity)) {
            low = qMin(low, value);
            high = qMax(high, value);
        }
        if (low <= 0 || high <= low * 5 / 4)
            return little; // ядра одинаковые
        for (auto it = capacity.cbegin(); it != capacity.cend(); ++it) {
            if (it.value() == low)
                little << it.key();
        }
        QStringList names;
        for (int cpu : std::as_const(little))
            names << QString::number(cpu);
        qInfo("armbrowser: фоновые вкладки — на медленных ядрах %s", qPrintable(names.join(QLatin1Char(','))));
        return little;
    }();
    return cpus;
}

static QList<int> allCpus()
{
    QList<int> cpus;
    const int count = int(sysconf(_SC_NPROCESSORS_CONF));
    for (int cpu = 0; cpu < count && cpu < CPU_SETSIZE; ++cpu)
        cpus << cpu;
    return cpus;
}

static QList<int> bigCpus()
{
    QList<int> cpus = allCpus();
    for (int cpu : littleCpus())
        cpus.removeAll(cpu);
    return cpus;
}

ResourceManager::ResourceManager(QObject* parent)
    : QObject(parent)
{
    m_totalRam = meminfoValue(readFile(QStringLiteral("/proc/meminfo")), "MemTotal");
    loadSettings();
    m_timer.setInterval(1000);
    m_timer.setTimerType(Qt::CoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, &ResourceManager::tick);
    // Фоновое вытеснение памяти обращается к m_cgroup: дождаться его до выхода.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [] {
        QThreadPool::globalInstance()->waitForDone(3000);
    });
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        // Замороженные процессы не смогут завершиться: размораживаем всё.
        for (Group& g : m_groups)
            setGroupFrozen(g, false);
        for (int uid : m_sessions.keys())
            commitSession(uid);
        saveSettings();
    });
}

void ResourceManager::initialize()
{
    if (!m_cgroup.setup(limits()))
        qWarning("Менеджер ресурсов: cgroups недоступны (%s); используется резервный режим",
            qPrintable(m_cgroup.lastError()));
    pinBrowserProcesses();
    m_lastTick = QDateTime::currentDateTimeUtc();
    m_timer.start();
}

void ResourceManager::setTabModel(TabModel* model)
{
    if (m_tabs == model)
        return;
    if (m_tabs)
        disconnect(m_tabs, nullptr, this, nullptr);
    m_tabs = model;
    if (m_tabs) {
        // Перед закрытием/выгрузкой и перед показом вкладку нужно разморозить,
        // иначе процесс страницы не ответит движку.
        connect(m_tabs, &TabModel::tabAboutToRelease, this, &ResourceManager::releaseTab, Qt::DirectConnection);
        connect(m_tabs, &TabModel::tabAboutToActivate, this, &ResourceManager::thawTab, Qt::DirectConnection);
    }
    Q_EMIT tabModelChanged();
}

// --- Настройки --------------------------------------------------------------

void ResourceManager::loadSettings()
{
    KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("Resources"));
    m_memoryBudgetPercent = qBound(10, group.readEntry("MemoryBudgetPercent", 40), 90);
    m_cpuCores = qBound(1, group.readEntry("CpuCores", QThread::idealThreadCount()), QThread::idealThreadCount());
    // Раньше задавалось только общее число ядер (квота времени): переносим его
    // в быстрые ядра и остаток — в медленные.
    const int big = int(bigCpus().size()), little = int(littleCpus().size());
    if (little) {
        const int oldCores = group.readEntry("CpuCores", big + little);
        m_bigCores = qBound(1, group.readEntry("BigCores", qMin(big, oldCores)), big);
        m_littleCores = qBound(1, group.readEntry("LittleCores", qMax(1, oldCores - big)), little);
        m_cpuCores = m_bigCores + m_littleCores;
    }
    m_freezeAfterMinutes = qBound(1, group.readEntry("FreezeAfterMinutes", 5), 240);
    m_unloadAfterMinutes = qBound(2, group.readEntry("UnloadAfterMinutes", 30), 24 * 60);
    m_systemReserve = quint64(qMax(128, group.readEntry("SystemReserveMiB", 800))) * MiB;

    KConfigGroup costs(KSharedConfig::openStateConfig(), QStringLiteral("PageCost"));
    for (const QString& host : costs.keyList())
        m_pageCost.insert(host, costs.readEntry(host, quint64(0)) * MiB);
}

void ResourceManager::saveSettings()
{
    KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("Resources"));
    group.writeEntry("MemoryBudgetPercent", m_memoryBudgetPercent);
    group.writeEntry("CpuCores", m_cpuCores);
    if (!littleCpus().isEmpty()) {
        group.writeEntry("BigCores", m_bigCores);
        group.writeEntry("LittleCores", m_littleCores);
    }
    group.writeEntry("FreezeAfterMinutes", m_freezeAfterMinutes);
    group.writeEntry("UnloadAfterMinutes", m_unloadAfterMinutes);
    group.sync();

    KConfigGroup costs(KSharedConfig::openStateConfig(), QStringLiteral("PageCost"));
    for (auto it = m_pageCost.cbegin(); it != m_pageCost.cend(); ++it)
        costs.writeEntry(it.key(), it.value() / MiB);
    costs.sync();
}

CgroupScope::Limits ResourceManager::limits() const
{
    CgroupScope::Limits l;
    l.memoryHighBytes = memoryCapBytes();
    // Ядра ограничиваются привязкой процессов к ним, а не квотой времени.
    l.cpuCores = 0;
    l.cpuWeight = 50;
    return l;
}

quint64 ResourceManager::memoryCapBytes() const
{
    return m_totalRam * quint64(m_memoryBudgetPercent) / 100;
}

void ResourceManager::setMemoryBudgetPercent(int value)
{
    value = qBound(10, value, 90);
    if (value == m_memoryBudgetPercent)
        return;
    m_memoryBudgetPercent = value;
    m_cgroup.applyLimits(limits());
    saveSettings();
    Q_EMIT settingsChanged();
}

void ResourceManager::setBigCores(int value)
{
    value = qBound(1, value, qMax(1, bigCoresAvailable()));
    if (littleCpus().isEmpty() || value == m_bigCores)
        return;
    m_bigCores = value;
    applyCpuSettings();
    saveSettings();
    Q_EMIT settingsChanged();
}

void ResourceManager::setLittleCores(int value)
{
    value = qBound(1, value, qMax(1, littleCoresAvailable()));
    if (littleCpus().isEmpty() || value == m_littleCores)
        return;
    m_littleCores = value;
    applyCpuSettings();
    saveSettings();
    Q_EMIT settingsChanged();
}

void ResourceManager::setCpuCores(int value)
{
    value = qBound(1, value, QThread::idealThreadCount());
    if (!littleCpus().isEmpty() || value == m_cpuCores)
        return;
    m_cpuCores = value;
    applyCpuSettings();
    saveSettings();
    Q_EMIT settingsChanged();
}

void ResourceManager::setFreezeAfterMinutes(int value)
{
    value = qBound(1, value, 240);
    if (value == m_freezeAfterMinutes)
        return;
    m_freezeAfterMinutes = value;
    saveSettings();
    Q_EMIT settingsChanged();
}

void ResourceManager::setUnloadAfterMinutes(int value)
{
    value = qBound(2, value, 24 * 60);
    if (value == m_unloadAfterMinutes)
        return;
    m_unloadAfterMinutes = value;
    saveSettings();
    Q_EMIT settingsChanged();
}

// --- Процессы страниц -------------------------------------------------------

void ResourceManager::registerTabProcess(int uid, uint nsPid, quint64 startTime)
{
    // Ищем WPEWebProcess, у которого внутренний PID и время запуска совпадают.
    int found = 0;
    const QDir proc(QStringLiteral("/proc"));
    for (const QString& entry : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool ok = false;
        const int pid = entry.toInt(&ok);
        if (!ok)
            continue;
        const QString base = QStringLiteral("/proc/") + entry;
        if (!readFile(base + QStringLiteral("/comm")).startsWith("WPEWebProcess"))
            continue;
        const QByteArray status = readFile(base + QStringLiteral("/status"));
        const int i = status.indexOf("NSpid:");
        if (i < 0)
            continue;
        const QList<QByteArray> ids = status.mid(i + 6, status.indexOf('\n', i) - i - 6).simplified().split(' ');
        if (ids.isEmpty() || ids.last().toUInt() != nsPid)
            continue;
        if (processStartTime(readFile(base + QStringLiteral("/stat"))) != startTime)
            continue;
        found = pid;
        break;
    }
    if (!found)
        return;

    // Вкладка могла переехать в другой процесс (переход на другой сайт).
    if (int old = m_uidToPid.value(uid); old && old != found) {
        if (auto it = m_groups.find(old); it != m_groups.end())
            it->uids.remove(uid);
    }
    m_uidToPid.insert(uid, found);

    Group& group = m_groups[found];
    if (group.pid == 0) {
        group.pid = found;
        group.name = QStringLiteral("web-%1").arg(found);
        if (m_cgroup.isActive()) {
            m_cgroup.ensureGroup(group.name);
            if (!m_cgroup.moveProcess(group.name, found))
                qWarning("Не удалось перенести процесс %d в группу %s", found, qPrintable(group.name));
            group.lastCpuUsec = m_cgroup.cpuUsageUsec(group.name).value_or(0);
        }
    }
    group.uids.insert(uid);
    applyPolicy();
}

ResourceManager::Group* ResourceManager::groupForUid(int uid)
{
    const int pid = m_uidToPid.value(uid);
    if (!pid)
        return nullptr;
    auto it = m_groups.find(pid);
    return it == m_groups.end() ? nullptr : &it.value();
}

void ResourceManager::setGroupFrozen(Group& group, bool frozen)
{
    if (group.frozen == frozen)
        return;
    bool ok;
    if (m_cgroup.isActive())
        ok = m_cgroup.setFrozen(group.name, frozen);
    else
        ok = ::kill(group.pid, frozen ? SIGSTOP : SIGCONT) == 0; // резервный режим
    if (ok) {
        if (group.frozen && !frozen)
            group.thawedAt = QDateTime::currentDateTimeUtc();
        group.frozen = frozen;
    }
    if (qEnvironmentVariableIntValue("ARMBROWSER_DEBUG_LAYOUT") == 1)
        qInfo("ARMZOOM %s %s (pid %d)%s", frozen ? "freeze" : "thaw", qPrintable(group.name), int(group.pid), ok ? "" : " failed");
    if (ok && frozen)
        reclaimFrozen(group);
}

void ResourceManager::reclaimFrozen(Group& group)
{
    // Замороженную вкладку не выгружаем, а вытесняем её память в swap:
    // сначала в zram, затем в файл подкачки на SSD. При возврате на вкладку
    // страница подкачивается обратно за доли секунды и не загружается заново.
    // Делаем это, только когда память действительно нужна.
    if (!m_cgroup.isActive() || group.memory < (32ull << 20))
        return;
    const bool tight = m_level != Normal || m_systemMemoryLow || m_memoryUsed > memoryCapBytes() * 6 / 10;
    if (!tight)
        return;
    // Запись в memory.reclaim блокирует, пока ядро сжимает страницы в zram
    // (сотни МБ — до секунды и дольше). В главном потоке это останавливало
    // подтверждение кадров страниц: видео на активной вкладке замирало.
    // Поэтому — в фоновом потоке и порциями по 64 МБ с паузами, без
    // всплесков нагрузки на процессор и память.
    if (m_reclaimRunning.loadAcquire())
        return;
    m_reclaimRunning.storeRelease(1);
    const QString name = group.name;
    const quint64 total = group.memory * 9 / 10;
    QThreadPool::globalInstance()->start([this, name, total] {
        constexpr quint64 chunk = 64ull << 20;
        for (quint64 done = 0; done < total; done += chunk) {
            if (!m_cgroup.reclaim(name, std::min(chunk, total - done)))
                break; // вытеснить больше нельзя (EAGAIN) или группа исчезла
            QThread::msleep(100);
        }
        m_reclaimRunning.storeRelease(0);
    });
    group.lastReclaim = QDateTime::currentDateTimeUtc();
}

bool ResourceManager::recentlyThawed(int uid) const
{
    const auto pid = m_uidToPid.value(uid);
    const auto it = m_groups.constFind(pid);
    return it != m_groups.cend() && it->thawedAt.isValid() && it->thawedAt.secsTo(QDateTime::currentDateTimeUtc()) < 30;
}

void ResourceManager::thawTab(int uid)
{
    if (Group* group = groupForUid(uid)) {
        setGroupFrozen(*group, false);
        // Сразу на быстрые ядра: страница быстрее подкачается и оживёт.
        setGroupCpus(*group, ForegroundCpus);
        if (m_cgroup.isActive() && group->weight != kActiveWeight) {
            m_cgroup.setCpuWeight(group->name, kActiveWeight);
            group->weight = kActiveWeight;
        }
    }
}

void ResourceManager::releaseTab(int uid)
{
    thawTab(uid);
    commitSession(uid);
    if (Group* group = groupForUid(uid))
        group->uids.remove(uid);
    m_uidToPid.remove(uid);
}

// --- Оценка стоимости страниц -----------------------------------------------

quint64 ResourceManager::estimateFor(const QUrl& url) const
{
    if (url.isEmpty() || url.scheme() == QLatin1String("about"))
        return kBlankPageCost;
    return m_pageCost.value(url.host().toLower(), kDefaultPageCost);
}

quint64 ResourceManager::tabMemory(int uid) const
{
    const int pid = m_uidToPid.value(uid);
    auto it = m_groups.constFind(pid);
    if (!pid || it == m_groups.cend() || it->uids.isEmpty())
        return 0;
    return it->memory / quint64(it->uids.size());
}

void ResourceManager::commitSession(int uid)
{
    auto it = m_sessions.find(uid);
    if (it == m_sessions.end())
        return;
    if (!it->host.isEmpty() && it->peak > 0) {
        const quint64 old = m_pageCost.value(it->host, 0);
        // Сглаженное значение: одна тяжёлая сессия не делает сайт «дорогим» навсегда.
        m_pageCost.insert(it->host, old ? (old * 7 + it->peak * 3) / 10 : it->peak);
    }
    m_sessions.erase(it);
}

// --- Измерения --------------------------------------------------------------

void ResourceManager::tick()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const double dt = qMax(0.001, m_lastTick.msecsTo(now) / 1000.0);
    m_lastTick = now;
    ++m_tickCount;
    // Сетевой процесс перезапускается (восстановление соединения) — раз в
    // полминуты проверяем привязку к ядрам заново.
    if (m_tickCount % 30 == 1)
        pinBrowserProcesses();

    sampleSystem(dt);
    sampleGroups(dt);
    computeLoad();
    applyPolicy();
    updateTabStats();
    Q_EMIT statsChanged();
}

void ResourceManager::sampleSystem(double dt)
{
    const QByteArray meminfo = readFile(QStringLiteral("/proc/meminfo"));
    const quint64 available = meminfoValue(meminfo, "MemAvailable");
    m_swapTotal = meminfoValue(meminfo, "SwapTotal");
    m_swapFree = meminfoValue(meminfo, "SwapFree");
    // Давление памяти во всей системе: какую долю времени программы ждали
    // память за последние 10 секунд.
    m_systemMemoryPressure = 0;
    const QByteArray psi = readFile(QStringLiteral("/proc/pressure/memory"));
    for (const QByteArray& line : psi.split('\n')) {
        if (!line.startsWith("some "))
            continue;
        const qsizetype at = line.indexOf("avg10=");
        if (at >= 0)
            m_systemMemoryPressure = line.mid(at + 6, line.indexOf(' ', at) - at - 6).toDouble();
    }

    // Потребление браузера: всё, что числится за его cgroup, кроме
    // неактивного файлового кэша (его ядро отдаст по первому требованию).
    if (auto current = m_cgroup.memoryCurrent()) {
        // Занятая память — без файлового кэша (его ядро отдаст само, а на
        // SSD он дешёвый), но с shmem: это буферы GPU и общая память
        // процессов, которые вытеснить можно только в swap.
        const auto stat = m_cgroup.memoryStat();
        const quint64 file = stat.value("file");
        const quint64 shmem = stat.value("shmem");
        const quint64 cache = file > shmem ? file - shmem : 0;
        m_memoryUsed = *current > cache ? *current - cache : *current;
    } else {
        // Резервный режим: сумма RSS процессов браузера.
        quint64 rss = 0;
        const long page = sysconf(_SC_PAGESIZE);
        QList<int> pids { getpid() };
        for (const Group& g : std::as_const(m_groups))
            pids << g.pid;
        for (int pid : pids) {
            const QList<QByteArray> statm = readFile(QStringLiteral("/proc/%1/statm").arg(pid)).split(' ');
            if (statm.size() > 1)
                rss += statm.at(1).toULongLong() * quint64(page);
        }
        m_memoryUsed = rss;
    }

    // Бюджет — сколько браузер может занять, не отнимая память у других
    // программ. По нему решается, пускать ли новую вкладку.
    m_systemAvailable = available;
    const quint64 cap = memoryCapBytes();
    const quint64 reachable = m_memoryUsed + (available > m_systemReserve ? available - m_systemReserve : 0);
    m_memoryBudget = qMax(kMinBudget, qMin(cap, reachable));
    if (m_cgroup.isActive()) {
        const auto ui = m_cgroup.memoryStat(QStringLiteral("ui"));
        const quint64 uiCurrent = m_cgroup.memoryCurrent(QStringLiteral("ui")).value_or(0);
        const quint64 uiFile = ui.value("file") > ui.value("shmem") ? ui.value("file") - ui.value("shmem") : 0;
        m_uiMemory = uiCurrent > uiFile ? uiCurrent - uiFile : uiCurrent;
    }

    if (auto usage = m_cgroup.cpuUsageUsec()) {
        if (m_lastBrowserCpuUsec)
            m_cpuCoresUsed = double(*usage - m_lastBrowserCpuUsec) / (dt * 1e6);
        m_lastBrowserCpuUsec = *usage;
    }

    debugDump(available);

    const auto memPsi = m_cgroup.pressure("memory");
    const auto cpuPsi = m_cgroup.pressure("cpu");
    m_memoryPressure = memPsi.someAvg10;
    m_cpuPressure = cpuPsi.someAvg10;

    // GPU: раз в 2 секунды — чтение fdinfo всех процессов не бесплатно.
    if (m_tickCount % 2 == 0) {
        const bool profiling = gpuProfilingEnabled();
        qreal gpuMem = 0;
        bool gpuMemKnown = false;
        quint64 engineNs = 0;
        QHash<QString, quint64> engineByClient;
        QSet<QByteArray> seenClients;
        const QList<int> pids = m_cgroup.isActive() ? m_cgroup.processes() : QList<int> { getpid() };
        for (int pid : pids) {
            const QString fdinfoDir = QStringLiteral("/proc/%1/fdinfo").arg(pid);
            const QStringList fds = QDir(fdinfoDir).entryList(QDir::Files);
            for (const QString& fd : fds) {
                const QByteArray info = readFile(fdinfoDir + QLatin1Char('/') + fd);
                if (!info.contains("drm-driver:\tpanthor") && !info.contains("drm-driver: panthor"))
                    continue;
                QByteArray clientId;
                quint64 resident = 0;
                quint64 engine = 0;
                for (const QByteArray& rawLine : info.split('\n')) {
                    const QByteArray line = rawLine.simplified();
                    if (line.startsWith("drm-client-id:"))
                        clientId = line.mid(14).trimmed();
                    else if (line.startsWith("drm-resident-memory:")) {
                        const QList<QByteArray> parts = line.mid(20).trimmed().split(' ');
                        resident = parts.value(0).toULongLong();
                        const QByteArray unit = parts.value(1);
                        if (unit == "KiB")
                            resident <<= 10;
                        else if (unit == "MiB")
                            resident <<= 20;
                        else if (unit == "GiB")
                            resident <<= 30;
                    } else if (line.startsWith("drm-engine-panthor:")) {
                        engine = line.mid(19).trimmed().split(' ').value(0).toULongLong();
                    }
                }
                if (clientId.isEmpty() || seenClients.contains(clientId))
                    continue;
                seenClients.insert(clientId);
                gpuMem += qreal(resident);
                gpuMemKnown = true;
                engineByClient.insert(QString::fromLatin1(clientId), engine);
                engineNs += engine;
            }
        }
        m_gpuMemory = gpuMemKnown ? gpuMem : -1;

        if (profiling && !engineByClient.isEmpty()) {
            // Доля времени GPU, занятая процессами браузера.
            quint64 delta = 0;
            for (auto it = engineByClient.cbegin(); it != engineByClient.cend(); ++it) {
                const quint64 prev = m_lastGpuEngineNs.value(it.key(), it.value());
                delta += it.value() >= prev ? it.value() - prev : 0;
            }
            m_lastGpuEngineNs = engineByClient;
            m_gpuLoad = qBound(0, int(delta / (dt * 2 * 1e7)), 100); // ns за 2 тика -> %
            m_gpuBrowserOnly = true;
        } else {
            static const QString loadPath = gpuDevfreqLoadPath();
            const QByteArray load = readFile(loadPath).trimmed();
            m_gpuLoad = load.isEmpty() ? -1 : load.split('@').first().toInt();
            m_gpuBrowserOnly = false;
        }
    }
}

void ResourceManager::debugDump(quint64 available) const
{
    static const bool enabled = qEnvironmentVariableIntValue("ARMBROWSER_DEBUG_RESOURCES") > 0;
    if (!enabled || m_tickCount % 5 != 0)
        return;
    const auto stat = m_cgroup.memoryStat();
    qInfo("resources: load=%d%% level=%d used=%lluM budget=%lluM cap=%lluM avail=%lluM | current=%lluM anon=%lluM file=%lluM shmem=%lluM | cpu=%.2f psi mem=%.1f cpu=%.1f | gpu mem=%.0fM load=%d",
        m_load, int(m_level), m_memoryUsed >> 20, m_memoryBudget >> 20, memoryCapBytes() >> 20, available >> 20,
        m_cgroup.memoryCurrent().value_or(0) >> 20, stat.value("anon") >> 20, stat.value("file") >> 20, stat.value("shmem") >> 20,
        m_cpuCoresUsed, m_memoryPressure, m_cpuPressure, m_gpuMemory / 1048576.0, m_gpuLoad);
    for (const Group& g : m_groups) {
        const auto gs = m_cgroup.memoryStat(g.name);
        qInfo("  %s tabs=%lld frozen=%d mem=%lluM anon=%lluM file=%lluM shmem=%lluM swap=%lluM cpu=%.2f",
            qPrintable(g.name), qlonglong(g.uids.size()), int(g.frozen), g.memory >> 20, gs.value("anon") >> 20,
            gs.value("file") >> 20, gs.value("shmem") >> 20,
            m_cgroup.swapCurrent(g.name).value_or(0) >> 20,
            g.cpuCores);
    }
}

void ResourceManager::sampleGroups(double dt)
{
    for (auto it = m_groups.begin(); it != m_groups.end();) {
        Group& g = it.value();
        const bool alive = QFile::exists(QStringLiteral("/proc/%1").arg(g.pid));
        if (!alive) {
            if (m_cgroup.isActive() && !m_cgroup.isPopulated(g.name))
                m_cgroup.removeGroup(g.name);
            for (int uid : std::as_const(g.uids)) {
                if (m_uidToPid.value(uid) == g.pid)
                    m_uidToPid.remove(uid);
            }
            it = m_groups.erase(it);
            continue;
        }
        if (m_cgroup.isActive()) {
            const auto stat = m_cgroup.memoryStat(g.name);
            const quint64 current = m_cgroup.memoryCurrent(g.name).value_or(0);
            const quint64 inactiveFile = stat.value("inactive_file");
            g.memory = current > inactiveFile ? current - inactiveFile : current;
            const quint64 usage = m_cgroup.cpuUsageUsec(g.name).value_or(0);
            g.cpuCores = g.lastCpuUsec && usage >= g.lastCpuUsec ? double(usage - g.lastCpuUsec) / (dt * 1e6) : 0;
            g.lastCpuUsec = usage;
        } else {
            const QList<QByteArray> statm = readFile(QStringLiteral("/proc/%1/statm").arg(g.pid)).split(' ');
            g.memory = statm.size() > 1 ? statm.at(1).toULongLong() * quint64(sysconf(_SC_PAGESIZE)) : 0;
        }
        ++it;
    }

    m_pagesMemory = 0;
    for (const Group& g : std::as_const(m_groups))
        m_pagesMemory += g.memory;

    // Пиковое потребление сайтов — для оценки следующих открытий.
    if (!m_tabs)
        return;
    for (int i = 0; i < m_tabs->rowCount(); ++i) {
        const auto& tab = m_tabs->tab(i);
        if (tab.unloaded)
            continue;
        const QString host = tab.url.host().toLower();
        TabSession& session = m_sessions[tab.uid];
        if (session.host != host) {
            if (!session.host.isEmpty())
                commitSession(tab.uid);
            TabSession& fresh = m_sessions[tab.uid];
            fresh.host = host;
            fresh.peak = 0;
        }
        const Group* g = groupForUid(tab.uid);
        if (g && g->uids.size() == 1 && !host.isEmpty())
            m_sessions[tab.uid].peak = qMax(m_sessions[tab.uid].peak, g->memory);
    }
}

void ResourceManager::computeLoad()
{
    // Индикатор показывает, какую часть своего предела браузер занял: так
    // число отражает аппетит самого браузера. Раньше делили на бюджет,
    // который сжимается, когда память заняли другие программы, и при
    // 140 МБ занятой памяти индикатор показывал больше половины.
    const quint64 cap = memoryCapBytes();
    const double memPct = cap ? 100.0 * double(m_memoryUsed) / double(cap) : 0;
    const double cpuPct = m_cpuCores ? 100.0 * m_cpuCoresUsed / m_cpuCores : 0;
    m_load = qBound(0, int(std::max(memPct, cpuPct) + 0.5), 999);

    // Нехватка памяти в системе — отдельное состояние: браузер в ней может
    // быть и не виноват. Цвет индикатора она не меняет (иначе жёлтый при
    // 40 %), но фоновые вкладки при ней замораживаются и уходят в swap.
    // Малый MemAvailable сам по себе не нехватка: на этой плате память
    // занимают видеобуферы, а позади — zram и swap на SSD. Нехватка — когда
    // свободной памяти мало И программы уже ждут её (PSI) или подкачка почти
    // заполнена. С запасом на выход, чтобы сообщение не мигало.
    // Порог — заметное ожидание (20 % времени за 10 с): короткие всплески
    // подкачки при переключении вкладок — норма. Сообщение гаснет, как только
    // ожидание спало ниже 10 % или память освободилась.
    const bool swapNearlyFull = m_swapTotal == 0 || m_swapFree < m_swapTotal / 10;
    const bool waiting = m_systemMemoryPressure >= (m_systemMemoryLow ? 10.0 : 20.0);
    m_systemMemoryLow = m_systemAvailable < m_systemReserve && (waiting || swapNearlyFull);

    // Уровень — по расходу самого браузера и по реальному давлению памяти
    // (PSI: процессы ждут память), а не по объёму свободной памяти: при
    // swap на SSD и zram малый MemAvailable ещё не означает тормозов.
    Level level = Normal;
    if (m_load >= kCriticalLoad || m_memoryPressure >= 25)
        level = Critical;
    else if (m_load >= kWarningLoad || m_memoryPressure >= 10 || m_cpuPressure >= 50)
        level = Warning;
    m_level = level;
}

// --- Политика вкладок -------------------------------------------------------

// Вкладку нельзя усыплять: играет звук, идёт звонок или сайт отмечен «Не
// усыплять» (мессенджеры, теряющие вход после долгой заморозки).
static bool keepAwake(const TabModel::Tab& tab, const ArmWebView* view)
{
    return tab.playingAudio || (view && view->isCapturingMedia())
        || SitePermissions::instance()->keepActive(tab.url);
}

int ResourceManager::bigCoresAvailable() const
{
    return int(bigCpus().size());
}

int ResourceManager::littleCoresAvailable() const
{
    return int(littleCpus().size());
}

// Ядра для процессов браузера. Быстрые — открытой вкладке и интерфейсу,
// медленные — фоновым вкладкам; вкладкам со звуком и звонками — те и другие.
// Берутся первые N ядер каждого вида. На одинаковых ядрах всем — одни и те же
// m_cpuCores ядер.
QList<int> ResourceManager::cpusFor(CpuSet set) const
{
    if (littleCpus().isEmpty())
        return allCpus().mid(0, qMax(1, m_cpuCores));
    const QList<int> big = bigCpus().mid(0, qMax(1, m_bigCores));
    const QList<int> little = littleCpus().mid(0, qMax(1, m_littleCores));
    switch (set) {
    case ForegroundCpus:
        return big;
    case BackgroundCpus:
        return little;
    case AllCpus:
        return big + little;
    }
    return big + little;
}

// Привязка ставится каждому потоку процесса; новые потоки наследуют её от
// создающих.
static bool setProcessCpus(int pid, const QList<int>& cpus)
{
    if (pid <= 0 || cpus.isEmpty())
        return false;
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int cpu : cpus)
        CPU_SET(cpu, &set);
    int changed = 0;
    const QStringList threads = QDir(QStringLiteral("/proc/%1/task").arg(pid)).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& tid : threads) {
        if (sched_setaffinity(tid.toInt(), sizeof(set), &set) == 0)
            ++changed;
    }
    return changed > 0;
}

void ResourceManager::setGroupCpus(Group& group, CpuSet set)
{
    if (group.cpuSet == set)
        return;
    if (setProcessCpus(group.pid, cpusFor(set)))
        group.cpuSet = set;
}

// Интерфейс — на быстрых ядрах, сетевой процесс — на всех выбранных.
void ResourceManager::pinBrowserProcesses()
{
    setProcessCpus(getpid(), cpusFor(ForegroundCpus));
    const QString self = QString::number(getpid());
    const QStringList entries = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& entry : entries) {
        bool ok = false;
        const int pid = entry.toInt(&ok);
        if (!ok)
            continue;
        const QByteArray stat = readFile(QStringLiteral("/proc/%1/stat").arg(pid));
        const qsizetype close = stat.lastIndexOf(')');
        if (close < 0 || !stat.mid(stat.indexOf('(') + 1, close - stat.indexOf('(') - 1).startsWith("WPENetworkProce"))
            continue;
        const QList<QByteArray> fields = stat.mid(close + 2).split(' ');
        if (fields.size() > 1 && fields.at(1) == self.toLatin1())
            setProcessCpus(pid, cpusFor(AllCpus));
    }
}

void ResourceManager::applyCpuSettings()
{
    m_cpuCores = littleCpus().isEmpty() ? qMax(1, m_cpuCores) : int(cpusFor(AllCpus).size());
    for (Group& g : m_groups)
        g.cpuSet = -1; // переназначить при следующем проходе политики
    pinBrowserProcesses();
    applyPolicy();
}

// Сайт вкладки — зарегистрированный домен (workspace.vk.ru → vk.ru): так
// WebKit делит процессы, и Service Worker сайта работает в процессе одной
// из его вкладок.
static QString siteOf(const QUrl& url)
{
    const QStringList labels = url.host().toLower().split(QLatin1Char('.'), Qt::SkipEmptyParts);
    if (labels.size() <= 2)
        return labels.join(QLatin1Char('.'));
    static const QSet<QString> secondLevel { QStringLiteral("com"), QStringLiteral("net"), QStringLiteral("org"),
        QStringLiteral("co"), QStringLiteral("gov"), QStringLiteral("edu"), QStringLiteral("ac"),
        QStringLiteral("msk"), QStringLiteral("spb") };
    const int keep = secondLevel.contains(labels.at(labels.size() - 2)) ? 3 : 2;
    return labels.mid(labels.size() - keep).join(QLatin1Char('.'));
}

void ResourceManager::applyPolicy()
{
    if (!m_tabs)
        return;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const int current = m_tabs->currentIndex();
    const int currentUid = current >= 0 ? m_tabs->tab(current).uid : -1;

    // Какие вкладки можно заморозить и какие пора выгрузить.
    QSet<int> freezable;
    QSet<int> mediaUids;
    QList<int> unloadIndexes;
    for (int i = 0; i < m_tabs->rowCount(); ++i) {
        const auto& tab = m_tabs->tab(i);
        if (const ArmWebView* view = m_tabs->viewAt(i); tab.playingAudio || (view && view->isCapturingMedia()))
            mediaUids.insert(tab.uid);
        if (i == current) {
            // Открытую вкладку пользователь «разморозил» сам.
            m_manualFrozen.remove(tab.uid);
            continue;
        }
        if (tab.unloaded)
            continue;
        // Заморожена кнопкой в панели индикатора — держим, пока вкладку не
        // откроют, даже если она простояла меньше положенного.
        if (m_manualFrozen.contains(tab.uid)) {
            freezable.insert(tab.uid);
            continue;
        }
        if (keepAwake(tab, m_tabs->viewAt(i)))
            continue;
        // Уже замороженная вкладка остаётся замороженной, пока её не откроют:
        // иначе при колебаниях нехватки памяти вкладки то замораживались, то
        // размораживались (и подкачивались обратно) по нескольку раз в минуту.
        if (const Group* g = groupForUid(tab.uid); g && g->frozen) {
            freezable.insert(tab.uid);
            continue;
        }
        const qint64 idleSec = tab.lastActive.secsTo(now);
        if (idleSec >= qint64(m_unloadAfterMinutes) * 60) {
            unloadIndexes << i;
            continue;
        }
        const bool timeToFreeze = idleSec >= qint64(m_freezeAfterMinutes) * 60;
        // Уступаем память другим программам и активной вкладке: при нехватке
        // памяти в системе или предупреждении — через 30 с простоя.
        const bool pressured = ((m_level == Warning || m_systemMemoryLow) && idleSec >= 30) || m_level == Critical;
        if ((timeToFreeze || pressured) && !tab.loading)
            freezable.insert(tab.uid);
    }

    // Сайты, у которых есть незамороженная вкладка. Их вкладки не
    // замораживаем: Service Worker сайта (через него идут запросы всех его
    // вкладок — VK WorkSpace, eXpress) мог оказаться в процессе фоновой
    // вкладки, и с её заморозкой зависали бы и открытые вкладки сайта.
    QHash<int, QString> uidSite;
    QSet<QString> awakeSites;
    for (int i = 0; i < m_tabs->rowCount(); ++i) {
        const auto& tab = m_tabs->tab(i);
        const QString site = siteOf(tab.url);
        uidSite.insert(tab.uid, site);
        if (!tab.unloaded && !freezable.contains(tab.uid) && !site.isEmpty())
            awakeSites.insert(site);
    }

    const bool freezePaused = m_noFreezeUntil.isValid() && now < m_noFreezeUntil;
    for (Group& g : m_groups) {
        const bool hasCurrent = g.uids.contains(currentUid);
        bool freeze = !freezePaused && !hasCurrent && !g.uids.isEmpty();
        for (int uid : std::as_const(g.uids))
            freeze = freeze && freezable.contains(uid) && !awakeSites.contains(uidSite.value(uid));
        if (freeze != g.frozen) {
            QStringList hosts;
            for (int uid : std::as_const(g.uids))
                hosts << uidSite.value(uid);
            hosts.removeDuplicates();
            qInfo("armbrowser: %s %s", freeze ? "замораживается" : "размораживается", qPrintable(hosts.join(QLatin1String(", "))));
        }
        setGroupFrozen(g, freeze);

        // Звук и звонки остаются на всех ядрах: им нужна ровная скорость.
        bool media = false;
        for (int uid : std::as_const(g.uids))
            media = media || mediaUids.contains(uid);
        if (!freeze)
            setGroupCpus(g, hasCurrent ? ForegroundCpus : media ? AllCpus : BackgroundCpus);

        const int weight = hasCurrent ? kActiveWeight : kBackgroundWeight;
        if (m_cgroup.isActive() && g.weight != weight && m_cgroup.setCpuWeight(g.name, weight))
            g.weight = weight;
    }

    // При нехватке памяти — повторно вытесняем замороженные вкладки, которые
    // успели подкачаться (например, их обновили в фоне), не чаще раза в 20 с.
    if (m_level != Normal || m_systemMemoryLow) {
        const QDateTime now2 = QDateTime::currentDateTimeUtc();
        for (Group& g : m_groups) {
            if (g.frozen && (!g.lastReclaim.isValid() || g.lastReclaim.secsTo(now2) >= 20))
                reclaimFrozen(g);
        }
    }

    // Выгрузка по времени — с конца списка, чтобы индексы не сдвигались.
    std::sort(unloadIndexes.begin(), unloadIndexes.end(), std::greater<int>());
    for (int i : std::as_const(unloadIndexes))
        m_tabs->setUnloaded(i, true);

    // Критическая нехватка: выгружаем самую давнюю фоновую вкладку, не чаще
    // раза в 3 секунды, чтобы успели освободиться ресурсы.
    // Выгружаем, только если система действительно задыхается (PSI): до
    // этого фоновые вкладки заморожены и вытеснены в swap, а выгрузка
    // стоит повторной загрузки страницы.
    if (m_level == Critical && m_memoryPressure >= 10 && m_memoryUsed > m_memoryBudget * 95 / 100
        && (!m_lastForcedUnload.isValid() || m_lastForcedUnload.secsTo(now) >= 3)) {
        int oldest = -1;
        for (int i = 0; i < m_tabs->rowCount(); ++i) {
            const auto& tab = m_tabs->tab(i);
            if (i == current || tab.unloaded || keepAwake(tab, m_tabs->viewAt(i)))
                continue;
            if (oldest < 0 || tab.lastActive < m_tabs->tab(oldest).lastActive)
                oldest = i;
        }
        if (oldest >= 0) {
            m_tabs->setUnloaded(oldest, true);
            m_lastForcedUnload = now;
        } else {
            Q_EMIT budgetExceeded();
        }
    }
}

void ResourceManager::updateTabStats()
{
    m_tabStats.clear();
    if (!m_tabs)
        return;
    for (int i = 0; i < m_tabs->rowCount(); ++i) {
        const auto& tab = m_tabs->tab(i);
        const Group* g = groupForUid(tab.uid);
        QVariantMap row;
        row.insert(QStringLiteral("index"), i);
        row.insert(QStringLiteral("uid"), tab.uid);
        row.insert(QStringLiteral("title"), tab.title.isEmpty() ? tab.url.toDisplayString() : tab.title);
        row.insert(QStringLiteral("memory"), qreal(tabMemory(tab.uid)));
        row.insert(QStringLiteral("cpu"), g && !g->uids.isEmpty() ? g->cpuCores / g->uids.size() : 0.0);
        row.insert(QStringLiteral("frozen"), g && g->frozen);
        row.insert(QStringLiteral("unloaded"), tab.unloaded);
        row.insert(QStringLiteral("current"), i == m_tabs->currentIndex());
        row.insert(QStringLiteral("playingAudio"), tab.playingAudio);
        m_tabStats.append(row);
    }
}

void ResourceManager::freezeTab(int index)
{
    if (!m_tabs || index < 0 || index >= m_tabs->rowCount() || index == m_tabs->currentIndex())
        return;
    if (Group* g = groupForUid(m_tabs->tab(index).uid)) {
        // Процесс общий для нескольких вкладок замораживаем, только если ни
        // одна из них не активна.
        const int current = m_tabs->currentIndex();
        const int currentUid = current >= 0 ? m_tabs->tab(current).uid : -1;
        if (!g->uids.contains(currentUid)) {
            // Без отметки следующая проверка политики (раз в секунду)
            // разморозила бы вкладку: она ещё не простояла 5 минут.
            for (int uid : std::as_const(g->uids))
                m_manualFrozen.insert(uid);
            setGroupFrozen(*g, true);
        }
    }
    updateTabStats();
    Q_EMIT statsChanged();
}

void ResourceManager::thawAll(const QString& reason)
{
    int thawed = 0;
    for (Group& g : m_groups) {
        if (g.frozen) {
            setGroupFrozen(g, false);
            ++thawed;
        }
    }
    m_manualFrozen.clear();
    m_noFreezeUntil = QDateTime::currentDateTimeUtc().addSecs(60);
    qInfo("armbrowser: %s — разморожено процессов: %d, заморозка приостановлена на минуту",
        qPrintable(reason), thawed);
    updateTabStats();
    Q_EMIT statsChanged();
}

void ResourceManager::unloadTab(int index)
{
    if (!m_tabs || index < 0 || index >= m_tabs->rowCount() || index == m_tabs->currentIndex())
        return;
    m_tabs->setUnloaded(index, true);
    updateTabStats();
    Q_EMIT statsChanged();
}

// --- Допуск новых вкладок ---------------------------------------------------

QVariantMap ResourceManager::checkNewTab(const QUrl& url) const
{
    // Новая вкладка допускается, если браузер останется в своём пределе и
    // система не задыхается (PSI). Свободная память системы здесь не
    // решает: при её нехватке фоновые вкладки уйдут в swap.
    const quint64 estimate = estimateFor(url);
    const quint64 cap = memoryCapBytes();
    const quint64 margin = cap / 20; // 5 % запаса, чтобы открытые сайты не начали тормозить
    const quint64 free = cap > m_memoryUsed + margin ? cap - m_memoryUsed - margin : 0;

    QVariantMap result;
    result.insert(QStringLiteral("estimate"), qreal(estimate));
    result.insert(QStringLiteral("available"), qreal(free));
    // CPU: если браузер уже упирается в квоту, новая вкладка замедлит открытые.
    const bool cpuSaturated = m_cpuCores && m_cpuCoresUsed / m_cpuCores >= 0.95;
    const bool memoryPressure = m_memoryPressure >= 10;
    result.insert(QStringLiteral("cpuSaturated"), cpuSaturated);
    result.insert(QStringLiteral("memoryPressure"), memoryPressure);

    if (estimate <= free && !cpuSaturated && !memoryPressure) {
        result.insert(QStringLiteral("allowed"), true);
        return result;
    }

    // Сколько можно освободить выгрузкой давно неиспользуемых вкладок.
    struct Candidate {
        int index;
        QDateTime lastActive;
        quint64 memory;
    };
    QList<Candidate> candidates;
    if (m_tabs) {
        for (int i = 0; i < m_tabs->rowCount(); ++i) {
            const auto& tab = m_tabs->tab(i);
            if (i == m_tabs->currentIndex() || tab.unloaded || keepAwake(tab, m_tabs->viewAt(i)))
                continue;
            candidates.append({ i, tab.lastActive, tabMemory(tab.uid) });
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.lastActive < b.lastActive; });
    const quint64 needed = estimate > free ? estimate - free : 0;
    quint64 freeable = 0;
    int count = 0;
    for (const Candidate& c : candidates) {
        if (freeable >= needed && count > 0)
            break;
        freeable += c.memory;
        ++count;
    }
    result.insert(QStringLiteral("allowed"), false);
    result.insert(QStringLiteral("freeable"), qreal(freeable));
    result.insert(QStringLiteral("unloadCount"), count);
    result.insert(QStringLiteral("canFit"), count > 0 && freeable >= needed);
    return result;
}

int ResourceManager::unloadToFit(qreal bytes)
{
    if (!m_tabs)
        return 0;
    const quint64 cap = memoryCapBytes();
    const quint64 margin = cap / 20;
    const quint64 free = cap > m_memoryUsed + margin ? cap - m_memoryUsed - margin : 0;
    const quint64 needed = quint64(bytes) > free ? quint64(bytes) - free : 0;

    QList<int> order;
    for (int i = 0; i < m_tabs->rowCount(); ++i) {
        const auto& tab = m_tabs->tab(i);
        if (i != m_tabs->currentIndex() && !tab.unloaded && !keepAwake(tab, m_tabs->viewAt(i)))
            order << i;
    }
    std::sort(order.begin(), order.end(), [this](int a, int b) { return m_tabs->tab(a).lastActive < m_tabs->tab(b).lastActive; });

    quint64 freed = 0;
    QList<int> toUnload;
    for (int i : std::as_const(order)) {
        if (freed >= needed && !toUnload.isEmpty())
            break;
        freed += tabMemory(m_tabs->tab(i).uid);
        toUnload << i;
    }
    for (int i : std::as_const(toUnload))
        m_tabs->setUnloaded(i, true);
    // Освобождённая память станет видна в следующем измерении; учитываем её сразу,
    // чтобы новая вкладка не была отклонена повторно.
    m_memoryUsed = m_memoryUsed > freed ? m_memoryUsed - freed : 0;
    return toUnload.size();
}
