// SPDX-License-Identifier: GPL-3.0-or-later
#include "CgroupScope.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QDBusVariant>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QThread>

#include <unistd.h>

static const QString kCgroupRoot = QStringLiteral("/sys/fs/cgroup");

// --- Типы D-Bus для StartTransientUnit(ssa(sv)a(sa(sv))) -----------------

struct UnitProperty {
    QString name;
    QDBusVariant value;
};
Q_DECLARE_METATYPE(UnitProperty)

struct AuxUnit {
    QString name;
    QList<UnitProperty> properties;
};
Q_DECLARE_METATYPE(AuxUnit)

static QDBusArgument& operator<<(QDBusArgument& arg, const UnitProperty& p)
{
    arg.beginStructure();
    arg << p.name << p.value;
    arg.endStructure();
    return arg;
}

static const QDBusArgument& operator>>(const QDBusArgument& arg, UnitProperty& p)
{
    arg.beginStructure();
    arg >> p.name >> p.value;
    arg.endStructure();
    return arg;
}

static QDBusArgument& operator<<(QDBusArgument& arg, const AuxUnit& u)
{
    arg.beginStructure();
    arg << u.name << u.properties;
    arg.endStructure();
    return arg;
}

static const QDBusArgument& operator>>(const QDBusArgument& arg, AuxUnit& u)
{
    arg.beginStructure();
    arg >> u.name >> u.properties;
    arg.endStructure();
    return arg;
}

// --- Вспомогательные функции -----------------------------------------------

static QByteArray readFile(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

static bool writeFile(const QString& path, const QByteArray& data)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Unbuffered))
        return false;
    return f.write(data) == data.size();
}

QString CgroupScope::currentCgroup()
{
    // В cgroup v2 строка одна: "0::/user.slice/...".
    const QByteArray content = readFile(QStringLiteral("/proc/self/cgroup"));
    for (const QByteArray& line : content.split('\n')) {
        if (line.startsWith("0::"))
            return QString::fromUtf8(line.mid(3)).trimmed();
    }
    return {};
}

QString CgroupScope::path(const QString& group) const
{
    return group.isEmpty() ? m_root : m_root + QLatin1Char('/') + group;
}

bool CgroupScope::startTransientScope(const Limits& limits)
{
    qDBusRegisterMetaType<UnitProperty>();
    qDBusRegisterMetaType<QList<UnitProperty>>();
    qDBusRegisterMetaType<AuxUnit>();
    qDBusRegisterMetaType<QList<AuxUnit>>();
    qDBusRegisterMetaType<QList<uint>>();

    const uint pid = static_cast<uint>(getpid());
    const QString unit = QStringLiteral("app-armbrowser-%1.scope").arg(pid);

    QList<UnitProperty> props;
    auto add = [&props](const char* name, const QVariant& value) {
        props.append({ QString::fromLatin1(name), QDBusVariant(value) });
    };
    add("Description", QStringLiteral("ARM Browser"));
    add("Slice", QStringLiteral("app.slice"));
    add("PIDs", QVariant::fromValue(QList<uint> { pid }));
    add("Delegate", true);
    add("CPUWeight", QVariant::fromValue<quint64>(limits.cpuWeight));
    if (limits.cpuCores > 0)
        add("CPUQuotaPerSecUSec", QVariant::fromValue<quint64>(quint64(limits.cpuCores) * 1000000));
    if (limits.memoryHighBytes > 0)
        add("MemoryHigh", QVariant::fromValue<quint64>(limits.memoryHighBytes));

    QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.systemd1"),
        QStringLiteral("/org/freedesktop/systemd1"), QStringLiteral("org.freedesktop.systemd1.Manager"),
        QStringLiteral("StartTransientUnit"));
    call << unit << QStringLiteral("fail") << QVariant::fromValue(props) << QVariant::fromValue(QList<AuxUnit>());

    QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 5000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        m_error = QStringLiteral("systemd: %1").arg(reply.errorMessage());
        return false;
    }

    // Переезд процесса происходит асинхронно: ждём, пока путь сменится.
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 3000) {
        const QString cg = currentCgroup();
        if (cg.endsWith(QLatin1Char('/') + unit)) {
            m_root = kCgroupRoot + cg;
            return true;
        }
        QThread::msleep(20);
    }
    m_error = QStringLiteral("процесс не был перенесён в %1").arg(unit);
    return false;
}

bool CgroupScope::setup(const Limits& limits)
{
    if (!QFile::exists(kCgroupRoot + QStringLiteral("/cgroup.controllers"))) {
        m_error = QStringLiteral("cgroup v2 не смонтирована");
        return false;
    }
    if (!startTransientScope(limits))
        return false;

    // Правило cgroup v2: процессы не могут жить в группе, у которой включены
    // контроллеры для подгрупп. Поэтому сначала переносим себя в "ui".
    const QString ui = ensureGroup(QStringLiteral("ui"));
    if (ui.isEmpty() || !moveProcess(QStringLiteral("ui"), getpid())) {
        m_error = QStringLiteral("не удалось создать группу ui");
        m_root.clear();
        return false;
    }
    if (!writeFile(m_root + QStringLiteral("/cgroup.subtree_control"), "+cpu +memory +pids")) {
        // Без контроллеров заморозка всё равно работает (cgroup.freeze есть всегда),
        // но веса CPU по вкладкам будут недоступны.
        m_error = QStringLiteral("контроллеры cpu/memory не делегированы");
    }
    return true;
}

void CgroupScope::applyLimits(const Limits& limits)
{
    if (!isActive())
        return;
    writeFile(m_root + QStringLiteral("/memory.high"),
        limits.memoryHighBytes ? QByteArray::number(limits.memoryHighBytes) : QByteArray("max"));
    writeFile(m_root + QStringLiteral("/cpu.max"),
        limits.cpuCores > 0 ? QByteArray::number(qint64(limits.cpuCores) * 100000) + " 100000" : QByteArray("max 100000"));
    writeFile(m_root + QStringLiteral("/cpu.weight"), QByteArray::number(limits.cpuWeight));
}

QString CgroupScope::ensureGroup(const QString& name)
{
    if (!isActive())
        return {};
    const QString p = path(name);
    if (!QDir(p).exists() && !QDir().mkdir(p))
        return {};
    return p;
}

bool CgroupScope::moveProcess(const QString& group, int pid)
{
    if (!isActive())
        return false;
    return writeFile(path(group) + QStringLiteral("/cgroup.procs"), QByteArray::number(pid));
}

bool CgroupScope::setCpuWeight(const QString& group, int weight)
{
    return isActive() && writeFile(path(group) + QStringLiteral("/cpu.weight"), QByteArray::number(qBound(1, weight, 10000)));
}

bool CgroupScope::setFrozen(const QString& group, bool frozen)
{
    return isActive() && writeFile(path(group) + QStringLiteral("/cgroup.freeze"), frozen ? "1" : "0");
}

bool CgroupScope::reclaim(const QString& group, quint64 bytes)
{
    // memory.reclaim возвращает EAGAIN, если вытеснить столько не удалось;
    // частичный результат нас тоже устраивает.
    return isActive() && bytes > 0 && writeFile(path(group) + QStringLiteral("/memory.reclaim"), QByteArray::number(bytes));
}

bool CgroupScope::isPopulated(const QString& group) const
{
    const QByteArray events = readFile(path(group) + QStringLiteral("/cgroup.events"));
    return events.contains("populated 1");
}

bool CgroupScope::removeGroup(const QString& group)
{
    return isActive() && !group.isEmpty() && QDir().rmdir(path(group));
}

std::optional<quint64> CgroupScope::memoryCurrent(const QString& group) const
{
    if (!isActive())
        return std::nullopt;
    bool ok = false;
    quint64 v = readFile(path(group) + QStringLiteral("/memory.current")).trimmed().toULongLong(&ok);
    return ok ? std::optional<quint64>(v) : std::nullopt;
}

std::optional<quint64> CgroupScope::swapCurrent(const QString& group) const
{
    if (!isActive())
        return std::nullopt;
    bool ok = false;
    quint64 v = readFile(path(group) + QStringLiteral("/memory.swap.current")).trimmed().toULongLong(&ok);
    return ok ? std::optional<quint64>(v) : std::nullopt;
}

QHash<QByteArray, quint64> CgroupScope::memoryStat(const QString& group) const
{
    QHash<QByteArray, quint64> result;
    if (!isActive())
        return result;
    const QByteArray content = readFile(path(group) + QStringLiteral("/memory.stat"));
    for (const QByteArray& line : content.split('\n')) {
        const int sp = line.indexOf(' ');
        if (sp > 0)
            result.insert(line.left(sp), line.mid(sp + 1).toULongLong());
    }
    return result;
}

std::optional<quint64> CgroupScope::cpuUsageUsec(const QString& group) const
{
    if (!isActive())
        return std::nullopt;
    const QByteArray content = readFile(path(group) + QStringLiteral("/cpu.stat"));
    for (const QByteArray& line : content.split('\n')) {
        if (line.startsWith("usage_usec "))
            return line.mid(11).toULongLong();
    }
    return std::nullopt;
}

CgroupScope::Pressure CgroupScope::pressure(const char* resource, const QString& group) const
{
    Pressure p;
    if (!isActive())
        return p;
    const QByteArray content = readFile(path(group) + QLatin1Char('/') + QLatin1String(resource) + QStringLiteral(".pressure"));
    for (const QByteArray& line : content.split('\n')) {
        const int i = line.indexOf("avg10=");
        if (i < 0)
            continue;
        const double value = line.mid(i + 6, line.indexOf(' ', i) - i - 6).toDouble();
        if (line.startsWith("some"))
            p.someAvg10 = value;
        else if (line.startsWith("full"))
            p.fullAvg10 = value;
    }
    return p;
}

QList<int> CgroupScope::processes(const QString& group, bool recursive) const
{
    QList<int> pids;
    if (!isActive())
        return pids;
    const QString base = path(group);
    for (const QByteArray& line : readFile(base + QStringLiteral("/cgroup.procs")).split('\n')) {
        bool ok = false;
        int pid = line.toInt(&ok);
        if (ok)
            pids.append(pid);
    }
    if (recursive) {
        const QStringList children = QDir(base).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString& child : children)
            pids += processes(group.isEmpty() ? child : group + QLatin1Char('/') + child, true);
    }
    return pids;
}
