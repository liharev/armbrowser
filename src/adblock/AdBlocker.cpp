// SPDX-License-Identifier: GPL-3.0-or-later
#include "AdBlocker.h"

#include "FilterConverter.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QQmlEngine>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThreadPool>

#include <malloc.h>

namespace {

constexpr char kFilterId[] = "armbrowser-adblock";
constexpr int kUpdateIntervalDays = 4;

// RU AdList вместе с EasyList — один список, поэтому исключения RU AdList
// действуют и на правила EasyList.
const QStringList kDefaultSources {
    QStringLiteral("https://easylist-downloads.adblockplus.org/ruadlist+easylist.txt"),
};

} // namespace

AdBlocker* AdBlocker::instance()
{
    static AdBlocker* blocker = new AdBlocker(QCoreApplication::instance());
    return blocker;
}

AdBlocker* AdBlocker::create(QQmlEngine*, QJSEngine*)
{
    auto* blocker = instance();
    QQmlEngine::setObjectOwnership(blocker, QQmlEngine::CppOwnership);
    return blocker;
}

AdBlocker::AdBlocker(QObject* parent)
    : QObject(parent)
{
    m_dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/adblock");
    QDir().mkpath(m_dataDir + QStringLiteral("/lists"));
    m_store = GRef<WebKitUserContentFilterStore>::adopt(
        webkit_user_content_filter_store_new(QString(m_dataDir + QStringLiteral("/store")).toUtf8().constData()));

    KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("AdBlock"));
    m_enabled = group.readEntry("Enabled", true);
    m_sources = group.readEntry("Sources", kDefaultSources);
    m_allowedSites = group.readEntry("AllowedSites", QStringList());

    KConfigGroup state(KSharedConfig::openStateConfig(), QStringLiteral("AdBlock"));
    m_lastUpdate = state.readEntry("LastUpdate", QDateTime());
    m_ruleCount = state.readEntry("RuleCount", 0);

    m_network.setAutoDeleteReplies(true);
    connect(&m_network, &QNetworkAccessManager::finished, this, &AdBlocker::onDownloadFinished);

    // Проверка раз в 6 часов: браузер может работать неделями без перезапуска.
    m_updateTimer.setInterval(6 * 60 * 60 * 1000);
    m_updateTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&m_updateTimer, &QTimer::timeout, this, [this] {
        if (m_enabled && (!m_lastUpdate.isValid() || m_lastUpdate.daysTo(QDateTime::currentDateTimeUtc()) >= kUpdateIntervalDays))
            updateNow();
    });
}

void AdBlocker::start()
{
    m_updateTimer.start();
    if (m_enabled)
        loadStoredFilter();
}

void AdBlocker::saveSettings()
{
    KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("AdBlock"));
    group.writeEntry("Enabled", m_enabled);
    group.writeEntry("Sources", m_sources);
    group.writeEntry("AllowedSites", m_allowedSites);
    group.sync();

    KConfigGroup state(KSharedConfig::openStateConfig(), QStringLiteral("AdBlock"));
    state.writeEntry("LastUpdate", m_lastUpdate);
    state.writeEntry("RuleCount", m_ruleCount);
    state.sync();
}

void AdBlocker::setStatus(Status status, const QString& error)
{
    m_status = status;
    m_error = error;
    Q_EMIT statusChanged();
}

void AdBlocker::setEnabled(bool enabled)
{
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    saveSettings();
    Q_EMIT enabledChanged();
    if (m_enabled && !m_filter)
        loadStoredFilter();
    applyAll();
}

void AdBlocker::setSources(const QStringList& sources)
{
    if (sources == m_sources)
        return;
    m_sources = sources;
    saveSettings();
    Q_EMIT sourcesChanged();
    updateNow();
}

QString AdBlocker::listPath(int index) const
{
    return m_dataDir + QStringLiteral("/lists/%1.txt").arg(index);
}

// --- Скомпилированный фильтр ------------------------------------------------

void AdBlocker::loadStoredFilter()
{
    webkit_user_content_filter_store_load(m_store.get(), kFilterId, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer) {
            GErrorPtr error;
            auto* filter = webkit_user_content_filter_store_load_finish(WEBKIT_USER_CONTENT_FILTER_STORE(source), result, error.out());
            auto* self = AdBlocker::instance();
            if (filter) {
                self->m_filter = GRef<WebKitUserContentFilter>::adopt(filter);
                self->setStatus(Ready);
                self->applyAll();
                const bool stale = !self->m_lastUpdate.isValid()
                    || self->m_lastUpdate.daysTo(QDateTime::currentDateTimeUtc()) >= kUpdateIntervalDays;
                if (stale)
                    self->updateNow();
                return;
            }
            // Фильтра ещё нет (первый запуск) или он от другой версии WebKit:
            // компилируем из сохранённых списков или скачиваем их.
            if (QFileInfo::exists(self->listPath(0)))
                self->compile();
            else
                self->updateNow();
        },
        nullptr);
}

void AdBlocker::compile()
{
    QStringList paths;
    for (int i = 0; i < m_sources.size(); ++i) {
        if (QFileInfo::exists(listPath(i)))
            paths << listPath(i);
    }
    if (paths.isEmpty()) {
        setStatus(Error, i18n("Списки фильтров не загружены"));
        return;
    }
    setStatus(Compiling);

    // Разбор ~90 тысяч строк занимает около секунды: в отдельном потоке,
    // чтобы не подвешивать интерфейс.
    QPointer<AdBlocker> guard(this);
    QThreadPool::globalInstance()->start([guard, paths] {
        QList<QByteArray> lists;
        for (const QString& path : paths) {
            QFile f(path);
            if (f.open(QIODevice::ReadOnly))
                lists << f.readAll();
        }
        auto result = FilterConverter::convert(lists);
        lists.clear();
        // Разбор временно занимает ~150 МБ; без malloc_trim glibc оставила бы
        // их за процессом, и бюджет браузера уменьшился бы до перезапуска.
        malloc_trim(0);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [guard, result = std::move(result)]() mutable {
            if (!guard)
                return;
            guard->m_ruleCount = result.networkRules + result.hidingSelectors;
            auto* json = new QByteArray(std::move(result.json));
            GBytes* bytes = g_bytes_new_with_free_func(json->constData(), gsize(json->size()),
                [](gpointer data) { delete static_cast<QByteArray*>(data); }, json);
            webkit_user_content_filter_store_save(guard->m_store.get(), kFilterId, bytes, nullptr,
                [](GObject* source, GAsyncResult* res, gpointer) {
                    GErrorPtr error;
                    auto* filter = webkit_user_content_filter_store_save_finish(WEBKIT_USER_CONTENT_FILTER_STORE(source), res, error.out());
                    AdBlocker::instance()->onCompiled(filter, error ? QString::fromUtf8(error.message()) : QString());
                },
                nullptr);
            g_bytes_unref(bytes);
        });
    });
}

void AdBlocker::onCompiled(WebKitUserContentFilter* filter, const QString& error)
{
    if (!filter) {
        qWarning("Блокировщик рекламы: не удалось скомпилировать правила: %s", qPrintable(error));
        setStatus(Error, i18n("Не удалось подготовить правила: %1", error));
        return;
    }
    m_filter = GRef<WebKitUserContentFilter>::adopt(filter);
    saveSettings();
    setStatus(Ready);
    // Тот же идентификатор: add_filter заменяет старый фильтр на новый.
    for (Manager& m : m_managers)
        m.filterApplied = false;
    applyAll();
}

// --- Загрузка списков -------------------------------------------------------

void AdBlocker::updateNow()
{
    if (m_status == Downloading || m_status == Compiling || m_sources.isEmpty())
        return;
    m_downloadIndex = -1;
    m_anyListChanged = false;
    m_error.clear();
    setStatus(Downloading);
    downloadNext();
}

void AdBlocker::downloadNext()
{
    ++m_downloadIndex;
    if (m_downloadIndex >= m_sources.size()) {
        // Все списки обработаны (успешно или нет).
        const bool haveLists = QFileInfo::exists(listPath(0));
        if (haveLists && (m_anyListChanged || !m_filter)) {
            compile();
        } else if (m_filter) {
            setStatus(m_error.isEmpty() ? Ready : Error, m_error);
        } else {
            setStatus(Error, m_error.isEmpty() ? i18n("Списки фильтров не загружены") : m_error);
        }
        return;
    }

    QNetworkRequest request(QUrl(m_sources.at(m_downloadIndex)));
    request.setTransferTimeout(60000);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("armbrowser"));
    const QFileInfo cached(listPath(m_downloadIndex));
    if (cached.exists())
        request.setHeader(QNetworkRequest::IfModifiedSinceHeader, cached.lastModified().toUTC());
    m_network.get(request);
}

void AdBlocker::onDownloadFinished(QNetworkReply* reply)
{
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    bool ok = false;
    if (reply->error() == QNetworkReply::NoError && code == 200) {
        const QByteArray body = reply->readAll();
        // Защита от страницы-заглушки провайдера или портала Wi-Fi вместо списка.
        if (body.startsWith("[Adblock") || body.startsWith("!")) {
            QSaveFile file(listPath(m_downloadIndex));
            if (file.open(QIODevice::WriteOnly) && file.write(body) == body.size() && file.commit()) {
                m_anyListChanged = true;
                ok = true;
            } else {
                m_error = i18n("Не удалось сохранить список фильтров: %1", file.errorString());
            }
        } else {
            m_error = i18n("%1: ответ не похож на список фильтров", reply->url().host());
        }
    } else if (code == 304) {
        ok = true; // список не изменился
    } else {
        m_error = i18n("Не удалось загрузить %1: %2", reply->url().host(), reply->errorString());
    }
    if (ok) {
        m_lastUpdate = QDateTime::currentDateTimeUtc();
        saveSettings();
    }
    downloadNext();
}

// --- Применение к страницам -------------------------------------------------

QString AdBlocker::siteKey(const QUrl& url)
{
    QString host = url.host().toLower();
    if (host.startsWith(QLatin1String("www.")))
        host.remove(0, 4);
    return host;
}

bool AdBlocker::isSiteAllowed(const QUrl& url) const
{
    const QString host = siteKey(url);
    if (host.isEmpty())
        return false;
    for (const QString& site : m_allowedSites) {
        if (host == site || host.endsWith(QLatin1Char('.') + site))
            return true;
    }
    return false;
}

void AdBlocker::setSiteAllowed(const QUrl& url, bool allowed)
{
    const QString host = siteKey(url);
    if (host.isEmpty() || allowed == isSiteAllowed(url))
        return;
    if (allowed) {
        m_allowedSites.append(host);
    } else {
        // Убираем и сам сайт, и родительские домены, из-за которых он разрешён.
        m_allowedSites.removeIf([&host](const QString& site) {
            return host == site || host.endsWith(QLatin1Char('.') + site);
        });
    }
    m_allowedSites.sort();
    saveSettings();
    Q_EMIT allowedSitesChanged();
    applyAll();
}

void AdBlocker::registerContentManager(WebKitUserContentManager* manager)
{
    g_object_weak_ref(G_OBJECT(manager), onManagerDestroyed, this);
    m_managers.append({ manager, QUrl(), false });
    apply(m_managers.last());
}

void AdBlocker::onManagerDestroyed(gpointer data, GObject* where)
{
    auto* self = static_cast<AdBlocker*>(data);
    self->m_managers.removeIf([where](const Manager& m) { return G_OBJECT(m.manager) == where; });
}

void AdBlocker::applyForUrl(WebKitUserContentManager* manager, const QUrl& url)
{
    for (Manager& m : m_managers) {
        if (m.manager == manager) {
            m.url = url;
            apply(m);
            return;
        }
    }
}

void AdBlocker::applyAll()
{
    for (Manager& m : m_managers)
        apply(m);
}

void AdBlocker::apply(Manager& m)
{
    const bool want = m_enabled && m_filter && !isSiteAllowed(m.url);
    if (want && !m.filterApplied) {
        webkit_user_content_manager_add_filter(m.manager, m_filter.get());
        m.filterApplied = true;
    } else if (!want && m.filterApplied) {
        webkit_user_content_manager_remove_filter_by_id(m.manager, kFilterId);
        m.filterApplied = false;
    }
}
