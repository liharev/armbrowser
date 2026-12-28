// SPDX-License-Identifier: GPL-3.0-or-later
#include "WindowState.h"

#include <KConfig>
#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QQmlEngine>
#include <QUuid>

namespace {

const char kGroup[] = "WindowState";
const char kRuleDescription[] = "ARM Browser: запоминать положение окна";
const char kAppId[] = "org.armbrowser.ArmBrowser";

} // namespace

WindowState* WindowState::instance()
{
    static WindowState* state = new WindowState(QCoreApplication::instance());
    return state;
}

WindowState* WindowState::create(QQmlEngine*, QJSEngine*)
{
    auto* state = instance();
    QQmlEngine::setObjectOwnership(state, QQmlEngine::CppOwnership);
    return state;
}

WindowState::WindowState(QObject* parent)
    : QObject(parent)
{
    const KConfigGroup group(KSharedConfig::openConfig(), QString::fromLatin1(kGroup));
    m_width = qMax(0, group.readEntry("NormalWidth", 0));
    m_height = qMax(0, group.readEntry("NormalHeight", 0));
    m_maximized = group.readEntry("Maximized", false);

    // Пишем не на каждый пиксель при перетаскивании края, а раз в секунду.
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(1000);
    connect(&m_saveTimer, &QTimer::timeout, this, &WindowState::flush);
}

void WindowState::update(int normalWidth, int normalHeight, bool maximized)
{
    if (normalWidth > 0 && normalHeight > 0) {
        m_width = normalWidth;
        m_height = normalHeight;
    }
    m_maximized = maximized;
    m_dirty = true;
    m_saveTimer.start();
}

void WindowState::flush()
{
    if (!m_dirty)
        return;
    m_dirty = false;
    KConfigGroup group(KSharedConfig::openConfig(), QString::fromLatin1(kGroup));
    if (m_width > 0 && m_height > 0) {
        group.writeEntry("NormalWidth", m_width);
        group.writeEntry("NormalHeight", m_height);
    }
    group.writeEntry("Maximized", m_maximized);
    group.sync();
}

void WindowState::setFullscreen(QWindow* window, bool fullscreen)
{
    if (!window)
        return;
    Qt::WindowStates states = window->windowStates() & ~Qt::WindowMinimized;
    if (fullscreen)
        states |= Qt::WindowFullScreen;
    else
        states &= ~Qt::WindowFullScreen;
    window->setWindowStates(states);
    if (!window->isVisible())
        window->setVisible(true);
}

void WindowState::ensureKWinPositionRule()
{
    KConfig rules(QStringLiteral("kwinrulesrc"), KConfig::NoGlobals);
    KConfigGroup general(&rules, QStringLiteral("General"));
    QStringList ids = general.readEntry("rules", QString()).split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString& id : std::as_const(ids)) {
        const KConfigGroup rule(&rules, id);
        if (rule.readEntry("Description", QString()) == QString::fromUtf8(kRuleDescription))
            return; // правило уже есть (возможно, его изменил пользователь)
    }

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    KConfigGroup rule(&rules, id);
    rule.writeEntry("Description", QString::fromUtf8(kRuleDescription));
    rule.writeEntry("wmclass", QString::fromLatin1(kAppId));
    rule.writeEntry("wmclassmatch", 1); // точное совпадение
    rule.writeEntry("wmclasscomplete", false);
    // 4 — «Запомнить»: KWin сохраняет положение при закрытии окна и
    // применяет его при следующем открытии.
    rule.writeEntry("positionrule", 4);
    ids << id;
    general.writeEntry("rules", ids.join(QLatin1Char(',')));
    general.writeEntry("count", int(ids.size()));
    rules.sync();

    // KWin перечитывает правила по сигналу.
    QDBusConnection::sessionBus().send(QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.KWin"), QStringLiteral("/KWin"), QStringLiteral("org.kde.KWin"), QStringLiteral("reconfigure")));
}
