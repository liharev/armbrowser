// SPDX-License-Identifier: GPL-3.0-or-later
#include "FilterConverter.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <algorithm>

namespace FilterConverter {
namespace {

// Типы ресурсов WebKit. Используются только типы, которые понимают все
// версии WebKit: неизвестный тип сорвал бы компиляцию.
enum Type : unsigned {
    TDocument = 1 << 0,
    TImage = 1 << 1,
    TStyle = 1 << 2,
    TScript = 1 << 3,
    TFont = 1 << 4,
    TRaw = 1 << 5,
    TSvg = 1 << 6,
    TMedia = 1 << 7,
    TPopup = 1 << 8,
    TPing = 1 << 9,
};
constexpr unsigned kSubresourceTypes = TImage | TStyle | TScript | TFont | TRaw | TSvg | TMedia | TPing;

QJsonArray typeArray(unsigned types)
{
    static const std::pair<unsigned, const char*> names[] = {
        { TDocument, "document" }, { TImage, "image" }, { TStyle, "style-sheet" },
        { TScript, "script" }, { TFont, "font" }, { TRaw, "raw" },
        { TSvg, "svg-document" }, { TMedia, "media" }, { TPopup, "popup" }, { TPing, "ping" },
    };
    QJsonArray a;
    for (const auto& [bit, name] : names) {
        if (types & bit)
            a.append(QLatin1String(name));
    }
    return a;
}

// Домен для if-domain/unless-domain: только ASCII в нижнем регистре
// (IDN переводится в punycode), "*" в начале — вместе с поддоменами.
QString webkitDomain(QString domain)
{
    domain = domain.trimmed().toLower();
    if (domain.isEmpty() || domain.contains(QLatin1Char('*')) || domain.contains(QLatin1Char('/')))
        return {};
    bool ascii = true;
    for (QChar c : std::as_const(domain)) {
        if (c.unicode() > 127) {
            ascii = false;
            break;
        }
    }
    if (!ascii) {
        domain = QString::fromLatin1(QUrl::toAce(domain));
        if (domain.isEmpty())
            return {};
    }
    for (QChar c : std::as_const(domain)) {
        const char16_t u = c.unicode();
        if (!((u >= 'a' && u <= 'z') || (u >= '0' && u <= '9') || u == '.' || u == '-' || u == '_'))
            return {};
    }
    return QLatin1Char('*') + domain;
}

struct DomainSplit {
    QStringList include;
    QStringList exclude;
};

DomainSplit splitDomains(const QString& list, QChar separator)
{
    DomainSplit split;
    for (const QString& raw : list.split(separator, Qt::SkipEmptyParts)) {
        const bool negated = raw.startsWith(QLatin1Char('~'));
        const QString d = webkitDomain(negated ? raw.mid(1) : raw);
        if (d.isEmpty())
            continue;
        (negated ? split.exclude : split.include).append(d);
    }
    split.include.removeDuplicates();
    split.exclude.removeDuplicates();
    split.include.sort();
    split.exclude.sort();
    return split;
}

// Шаблон Adblock Plus -> регулярное выражение url-filter в подмножестве,
// которое поддерживает WebKit (без |, {n}, обратных ссылок, только ASCII).
// Пустая строка — шаблон нельзя выразить.
QString urlFilter(QString pattern, bool* matchesEverything)
{
    *matchesEverything = false;
    QString prefix;
    QString suffix;
    if (pattern.startsWith(QLatin1String("||"))) {
        prefix = QStringLiteral("^[^:]+://+([^:/]+\\.)?");
        pattern.remove(0, 2);
    } else if (pattern.startsWith(QLatin1Char('|'))) {
        prefix = QStringLiteral("^");
        pattern.remove(0, 1);
    }
    if (pattern.endsWith(QLatin1Char('|'))) {
        suffix = QStringLiteral("$");
        pattern.chop(1);
    }

    QString body;
    body.reserve(pattern.size() * 2);
    for (QChar c : std::as_const(pattern)) {
        const char16_t u = c.unicode();
        if (u > 126 || u < 33)
            return {}; // не ASCII или пробел
        switch (u) {
        case '*':
            if (!body.endsWith(QLatin1String(".*")))
                body += QLatin1String(".*");
            break;
        case '^':
            body += QLatin1String("[^a-zA-Z0-9_.%-]");
            break;
        case '|':
            return {}; // | в середине шаблона
        case '.': case '+': case '?': case '$': case '{': case '}':
        case '(': case ')': case '[': case ']': case '\\':
            body += QLatin1Char('\\');
            body += c;
            break;
        default:
            body += c;
        }
    }

    // Без привязки к началу ".*" в начале и в конце лишние: WebKit ищет
    // подстроку, а лишние .* только раздувают автомат.
    if (prefix.isEmpty()) {
        while (body.startsWith(QLatin1String(".*")))
            body.remove(0, 2);
    }
    if (suffix.isEmpty()) {
        while (body.endsWith(QLatin1String(".*")) && !body.endsWith(QLatin1String("\\.*")))
            body.chop(2);
    }
    if (body.isEmpty() && prefix.size() <= 1 && suffix.isEmpty()) {
        *matchesEverything = true;
        return QStringLiteral(".*");
    }
    return prefix + body + suffix;
}

struct NetworkRule {
    QJsonObject trigger;
    bool exception = false;
    enum Kind { Normal, DocumentAllow, GenericHideAllow, ElemHideAllow } kind = Normal;
};

// Разбор сетевого правила. false — правило нельзя выразить в WebKit.
bool parseNetworkRule(QString line, NetworkRule* rule)
{
    if (line.startsWith(QLatin1String("@@"))) {
        rule->exception = true;
        line.remove(0, 2);
    }

    QString pattern = line;
    QString options;
    const int dollar = line.lastIndexOf(QLatin1Char('$'));
    if (dollar >= 0) {
        const QString tail = line.mid(dollar + 1);
        static const QString allowed = QStringLiteral("abcdefghijklmnopqrstuvwxyz0123456789~,=|._-*");
        bool looksLikeOptions = !tail.isEmpty();
        for (QChar c : tail) {
            if (!allowed.contains(c.toLower()) && c.unicode() < 128) {
                looksLikeOptions = false;
                break;
            }
        }
        if (looksLikeOptions) {
            pattern = line.left(dollar);
            options = tail;
        }
    }

    // Регулярные выражения ABP слишком часто используют то, чего нет в WebKit.
    if (pattern.size() > 2 && pattern.startsWith(QLatin1Char('/')) && pattern.endsWith(QLatin1Char('/')))
        return false;

    unsigned types = 0;
    unsigned negatedTypes = 0;
    bool thirdParty = false;
    bool firstParty = false;
    bool caseSensitive = false;
    bool subdocument = false;
    bool onlyObject = false;
    bool genericHide = false;
    bool elemHide = false;
    DomainSplit domains;

    for (const QString& rawOption : options.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const bool negated = rawOption.startsWith(QLatin1Char('~'));
        QString name = (negated ? rawOption.mid(1) : rawOption).toLower();
        QString value;
        if (int eq = name.indexOf(QLatin1Char('=')); eq >= 0) {
            value = rawOption.mid(rawOption.indexOf(QLatin1Char('=')) + 1);
            name.truncate(eq);
        }

        unsigned type = 0;
        if (name == QLatin1String("third-party") || name == QLatin1String("3p")) {
            (negated ? firstParty : thirdParty) = true;
            continue;
        } else if (name == QLatin1String("first-party") || name == QLatin1String("1p")) {
            (negated ? thirdParty : firstParty) = true;
            continue;
        } else if (name == QLatin1String("domain") || name == QLatin1String("from")) {
            domains = splitDomains(value, QLatin1Char('|'));
            if (domains.include.isEmpty() && domains.exclude.isEmpty())
                return false;
            continue;
        } else if (name == QLatin1String("match-case")) {
            caseSensitive = true;
            continue;
        } else if (name == QLatin1String("important")) {
            continue;
        } else if (name == QLatin1String("generichide") || name == QLatin1String("ghide")) {
            genericHide = true;
            continue;
        } else if (name == QLatin1String("elemhide") || name == QLatin1String("ehide")) {
            elemHide = true;
            continue;
        } else if (name == QLatin1String("script")) {
            type = TScript;
        } else if (name == QLatin1String("image")) {
            type = TImage | TSvg;
        } else if (name == QLatin1String("stylesheet") || name == QLatin1String("css")) {
            type = TStyle;
        } else if (name == QLatin1String("font")) {
            type = TFont;
        } else if (name == QLatin1String("media")) {
            type = TMedia;
        } else if (name == QLatin1String("xmlhttprequest") || name == QLatin1String("xhr")
            || name == QLatin1String("websocket") || name == QLatin1String("other")) {
            type = TRaw;
        } else if (name == QLatin1String("ping")) {
            type = TPing;
        } else if (name == QLatin1String("popup")) {
            type = TPopup;
        } else if (name == QLatin1String("subdocument") || name == QLatin1String("frame")) {
            type = TDocument;
            if (!negated)
                subdocument = true;
        } else if (name == QLatin1String("document") || name == QLatin1String("doc")) {
            type = TDocument;
        } else if (name == QLatin1String("all")) {
            type = kSubresourceTypes | TDocument | TPopup;
        } else if (name == QLatin1String("object") || name == QLatin1String("object-subrequest")) {
            // Плагинов в WebKit нет: правило для одних объектов ничего не делает.
            if (!negated)
                onlyObject = true;
            continue;
        } else {
            // $csp, $redirect, $removeparam, $badfilter и прочее не выражается.
            return false;
        }
        (negated ? negatedTypes : types) |= type;
    }

    bool everything = false;
    const QString filter = urlFilter(pattern, &everything);
    if (filter.isEmpty())
        return false;

    QJsonObject trigger;
    trigger.insert(QStringLiteral("url-filter"), filter);
    if (caseSensitive)
        trigger.insert(QStringLiteral("url-filter-is-case-sensitive"), true);

    if (rule->exception && (types & TDocument) && !subdocument && !genericHide && !elemHide) {
        // @@||site^$document — сайт целиком без блокировки.
        QString host = pattern;
        if (!host.startsWith(QLatin1String("||")))
            return false;
        host.remove(0, 2);
        while (host.endsWith(QLatin1Char('^')) || host.endsWith(QLatin1Char('/')) || host.endsWith(QLatin1Char('|')))
            host.chop(1);
        const QString domain = webkitDomain(host);
        if (domain.isEmpty())
            return false;
        rule->kind = NetworkRule::DocumentAllow;
        rule->trigger = QJsonObject {
            { QStringLiteral("url-filter"), QStringLiteral(".*") },
            { QStringLiteral("if-domain"), QJsonArray { domain } },
        };
        return true;
    }

    if (genericHide || elemHide) {
        if (!rule->exception)
            return false;
        // Правило срабатывает на адрес документа, к которому применяется
        // скрытие элементов.
        rule->kind = elemHide ? NetworkRule::ElemHideAllow : NetworkRule::GenericHideAllow;
        rule->trigger = trigger;
        return true;
    }

    if (onlyObject && !types)
        return false;

    unsigned resourceTypes;
    if (types)
        resourceTypes = types;
    else if (negatedTypes)
        resourceTypes = (kSubresourceTypes | (thirdParty ? unsigned(TDocument) : 0u)) & ~negatedTypes;
    else
        // Как в Adblock Plus: без указания типа правило не блокирует переход
        // на страницу. Сторонний документ не бывает страницей верхнего уровня,
        // поэтому для $third-party рамки (iframe) блокируются тоже.
        resourceTypes = kSubresourceTypes | (thirdParty ? unsigned(TDocument) : 0u);
    if (!resourceTypes)
        return false;

    // Правило без ограничений по адресу заблокировало бы всё подряд.
    if (everything && domains.include.isEmpty() && !rule->exception)
        return false;

    trigger.insert(QStringLiteral("resource-type"), typeArray(resourceTypes));
    if (resourceTypes == TDocument && subdocument)
        trigger.insert(QStringLiteral("load-context"), QJsonArray { QStringLiteral("child-frame") });
    if (thirdParty != firstParty)
        trigger.insert(QStringLiteral("load-type"), QJsonArray { thirdParty ? QStringLiteral("third-party") : QStringLiteral("first-party") });
    // В WebKit нельзя сочетать if-domain и unless-domain: при смешанном
    // списке берём только положительные домены.
    if (!domains.include.isEmpty())
        trigger.insert(QStringLiteral("if-domain"), QJsonArray::fromStringList(domains.include));
    else if (!domains.exclude.isEmpty())
        trigger.insert(QStringLiteral("unless-domain"), QJsonArray::fromStringList(domains.exclude));

    rule->trigger = trigger;
    return true;
}

bool supportedSelector(const QString& selector)
{
    if (selector.isEmpty() || selector.startsWith(QLatin1Char('+')) || selector.startsWith(QLatin1Char('^')))
        return false;
    // Процедурные псевдоклассы расширений-блокировщиков: в CSS их нет.
    static const char* const unsupported[] = {
        ":-abp-", ":contains(", ":has-text(", ":xpath(", ":matches-css", ":matches-attr(",
        ":matches-path(", ":matches-prop(", ":min-text-length(", ":style(", ":remove(",
        ":remove-attr(", ":remove-class(", ":upward(", ":watch-attr(", ":others(", ":if(",
        ":if-not(", ":nth-ancestor(", ":properties(", ":shadow(", "{", "}",
    };
    for (const char* token : unsupported) {
        if (selector.contains(QLatin1String(token), Qt::CaseInsensitive))
            return false;
    }
    return true;
}

QJsonObject hideRule(const QStringList& selectors, const char* domainKey, const QStringList& domains)
{
    QJsonObject trigger { { QStringLiteral("url-filter"), QStringLiteral(".*") } };
    if (domainKey && !domains.isEmpty())
        trigger.insert(QLatin1String(domainKey), QJsonArray::fromStringList(domains));
    return QJsonObject {
        { QStringLiteral("trigger"), trigger },
        { QStringLiteral("action"), QJsonObject {
            { QStringLiteral("type"), QStringLiteral("css-display-none") },
            { QStringLiteral("selector"), selectors.join(QStringLiteral(", ")) },
        } },
    };
}

QJsonObject actionRule(const QJsonObject& trigger, const char* type)
{
    return QJsonObject {
        { QStringLiteral("trigger"), trigger },
        { QStringLiteral("action"), QJsonObject { { QStringLiteral("type"), QLatin1String(type) } } },
    };
}

// Невалидный селектор WebKit пропускает вместе со всем правилом, поэтому
// селекторы объединяются небольшими группами.
constexpr int kSelectorsPerRule = 100;

void appendHideRules(QJsonArray& out, int& counter, QStringList selectors, const char* domainKey, const QStringList& domains)
{
    selectors.removeDuplicates();
    counter += int(selectors.size());
    for (int i = 0; i < selectors.size(); i += kSelectorsPerRule)
        out.append(hideRule(selectors.mid(i, kSelectorsPerRule), domainKey, domains));
}

} // namespace

Result convert(const QList<QByteArray>& lists)
{
    Result result;

    QStringList genericSelectors;                 // ##sel
    QHash<QString, QStringList> genericExcluded;  // ~a.com##sel: sel -> исключённые домены
    QMap<QStringList, QStringList> specific;      // a.com,b.com##sel: домены -> селекторы
    QSet<QString> globalHideExceptions;           // #@#sel
    QHash<QString, QSet<QString>> hideExceptions; // a.com#@#sel: sel -> домены

    QList<QJsonObject> blocks, exceptions, documentAllows, genericHideAllows, elemHideAllows;

    static const char* const unsupportedSeparators[] = { "#@?#", "#@$#", "#@%#", "#?#", "#$#", "#%#", "$$", "$@$" };

    for (const QByteArray& list : lists) {
        for (const QByteArray& rawLine : list.split('\n')) {
            const QString line = QString::fromUtf8(rawLine).trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1Char('!')) || line.startsWith(QLatin1Char('[')))
                continue;

            // Косметические правила: домены, разделитель, селектор.
            int sepIndex = -1;
            int sepLength = 0;
            bool exception = false;
            for (const char* sep : { "#@#", "##" }) {
                const int i = line.indexOf(QLatin1String(sep));
                if (i >= 0 && (sepIndex < 0 || i < sepIndex)) {
                    sepIndex = i;
                    sepLength = int(qstrlen(sep));
                    exception = sep[1] == '@';
                }
            }
            bool unsupportedCosmetic = false;
            for (const char* sep : unsupportedSeparators) {
                const int i = line.indexOf(QLatin1String(sep));
                if (i >= 0 && (sepIndex < 0 || i <= sepIndex)
                    && !line.left(i).contains(QLatin1Char('/')) && !line.left(i).contains(QLatin1Char('|'))) {
                    unsupportedCosmetic = true;
                    break;
                }
            }
            if (unsupportedCosmetic) {
                ++result.skipped;
                continue;
            }
            const bool cosmetic = sepIndex >= 0 && !line.left(sepIndex).contains(QLatin1Char('/'))
                && !line.left(sepIndex).contains(QLatin1Char('|')) && !line.left(sepIndex).contains(QLatin1Char('$'));
            if (cosmetic) {
                const QString selector = line.mid(sepIndex + sepLength).trimmed();
                if (!supportedSelector(selector)) {
                    ++result.skipped;
                    continue;
                }
                const DomainSplit domains = splitDomains(line.left(sepIndex), QLatin1Char(','));
                const bool hadDomains = sepIndex > 0;
                if (hadDomains && domains.include.isEmpty() && domains.exclude.isEmpty()) {
                    ++result.skipped; // домены есть, но ни один не выразим
                    continue;
                }
                if (exception) {
                    if (domains.include.isEmpty())
                        globalHideExceptions.insert(selector);
                    else
                        for (const QString& d : domains.include)
                            hideExceptions[selector].insert(d);
                } else if (!domains.include.isEmpty()) {
                    specific[domains.include].append(selector);
                } else if (!domains.exclude.isEmpty()) {
                    genericExcluded[selector] += domains.exclude;
                } else {
                    genericSelectors.append(selector);
                }
                continue;
            }

            NetworkRule rule;
            if (!parseNetworkRule(line, &rule)) {
                ++result.skipped;
                continue;
            }
            ++result.networkRules;
            switch (rule.kind) {
            case NetworkRule::DocumentAllow:
                documentAllows.append(actionRule(rule.trigger, "ignore-previous-rules"));
                break;
            case NetworkRule::GenericHideAllow:
                genericHideAllows.append(actionRule(rule.trigger, "ignore-previous-rules"));
                break;
            case NetworkRule::ElemHideAllow:
                elemHideAllows.append(actionRule(rule.trigger, "ignore-previous-rules"));
                break;
            case NetworkRule::Normal:
                (rule.exception ? exceptions : blocks).append(actionRule(rule.trigger, rule.exception ? "ignore-previous-rules" : "block"));
                break;
            }
        }
    }

    // Исключения скрытия: глобальные убирают селектор, доменные добавляются
    // к списку доменов, где общий селектор не применяется.
    QStringList plainGeneric;
    for (const QString& selector : std::as_const(genericSelectors)) {
        if (globalHideExceptions.contains(selector))
            continue;
        if (auto it = hideExceptions.constFind(selector); it != hideExceptions.cend())
            genericExcluded[selector] += QStringList(it->cbegin(), it->cend());
        else if (!genericExcluded.contains(selector))
            plainGeneric.append(selector);
    }
    QMap<QStringList, QStringList> excludedGroups;
    for (auto it = genericExcluded.begin(); it != genericExcluded.end(); ++it) {
        if (globalHideExceptions.contains(it.key()))
            continue;
        QStringList domains = it.value();
        domains.removeDuplicates();
        domains.sort();
        excludedGroups[domains].append(it.key());
    }

    // Порядок важен: ignore-previous-rules отменяет только правила выше себя.
    //   1. общее скрытие элементов
    //   2. исключения $generichide
    //   3. скрытие для конкретных сайтов
    //   4. исключения $elemhide
    //   5. блокировка запросов
    //   6. исключения @@
    //   7. сайты целиком без блокировки ($document)
    QJsonArray out;
    appendHideRules(out, result.hidingSelectors, plainGeneric, nullptr, {});
    for (auto it = excludedGroups.cbegin(); it != excludedGroups.cend(); ++it)
        appendHideRules(out, result.hidingSelectors, it.value(), "unless-domain", it.key());
    for (const QJsonObject& r : std::as_const(genericHideAllows))
        out.append(r);
    for (auto it = specific.cbegin(); it != specific.cend(); ++it) {
        // Селекторы, для которых часть доменов исключена через #@#.
        QStringList plain;
        QMap<QStringList, QStringList> reduced;
        for (const QString& selector : it.value()) {
            if (globalHideExceptions.contains(selector))
                continue;
            if (auto ex = hideExceptions.constFind(selector); ex != hideExceptions.cend()) {
                QStringList domains;
                for (const QString& d : it.key()) {
                    if (!ex->contains(d))
                        domains.append(d);
                }
                if (!domains.isEmpty())
                    reduced[domains].append(selector);
            } else {
                plain.append(selector);
            }
        }
        appendHideRules(out, result.hidingSelectors, plain, "if-domain", it.key());
        for (auto r = reduced.cbegin(); r != reduced.cend(); ++r)
            appendHideRules(out, result.hidingSelectors, r.value(), "if-domain", r.key());
    }
    for (const QJsonObject& r : std::as_const(elemHideAllows))
        out.append(r);
    for (const QJsonObject& r : std::as_const(blocks))
        out.append(r);
    for (const QJsonObject& r : std::as_const(exceptions))
        out.append(r);
    for (const QJsonObject& r : std::as_const(documentAllows))
        out.append(r);

    result.json = QJsonDocument(out).toJson(QJsonDocument::Compact);
    return result;
}

} // namespace FilterConverter
