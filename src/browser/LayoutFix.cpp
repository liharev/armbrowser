// SPDX-License-Identifier: GPL-3.0-or-later
#include "LayoutFix.h"
#include "UrlUtils.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QMutex>
#include <QRegularExpression>
#include <QSet>

#include <hunspell/hunspell.h>

namespace {

// Одни и те же клавиши в раскладках «us» и «ru» (ЙЦУКЕН).
const QString kLatin = QStringLiteral(
    "`qwertyuiop[]asdfghjkl;'zxcvbnm,./"
    "~QWERTYUIOP{}ASDFGHJKL:\"ZXCVBNM<>?"
    "@#$^&|");
const QString kCyrillic = QString::fromUtf8(
    "ёйцукенгшщзхъфывапролджэячсмитьбю."
    "ЁЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ,"
    "\"№;:?/");

// Доменные зоны, по которым переведённый текст считается адресом.
const QSet<QString>& knownTlds()
{
    static const QSet<QString> tlds = [] {
        QSet<QString> s;
        for (const char* t : { "ru", "com", "net", "org", "info", "biz", "io", "me", "co", "app", "dev", "ai",
                 "tv", "su", "by", "kz", "ua", "uz", "am", "ge", "az", "kg", "tj", "md", "eu", "de", "uk", "us",
                 "fr", "it", "es", "pl", "cz", "fi", "se", "no", "nl", "be", "ch", "at", "jp", "cn", "in", "online",
                 "site", "store", "shop", "pro", "xyz", "club", "tech", "edu", "gov", "mil", "int", "moscow", "spb",
                 "express", "cloud", "page", "news", "blog", "live", "media", "gg", "ly", "to", "cc" })
            s.insert(QString::fromLatin1(t));
        s.insert(QString::fromUtf8("рф"));
        s.insert(QString::fromUtf8("рус"));
        s.insert(QString::fromUtf8("москва"));
        return s;
    }();
    return tlds;
}

// В системе есть и русская, и латинская раскладки.
bool hasRussianAndLatin()
{
    static const bool result = [] {
        const KSharedConfigPtr config = KSharedConfig::openConfig(QStringLiteral("kxkbrc"), KConfig::NoGlobals);
        const QStringList layouts = KConfigGroup(config, QStringLiteral("Layout")).readEntry("LayoutList", QString())
                                        .split(QLatin1Char(','), Qt::SkipEmptyParts);
        bool ru = false, latin = false;
        for (const QString& l : layouts) {
            const QString base = l.trimmed().section(QLatin1Char('('), 0, 0);
            ru = ru || base == QLatin1String("ru");
            latin = latin || base == QLatin1String("us") || base == QLatin1String("gb");
        }
        // Настройки раскладок нет — в России почти всегда ru + us.
        return layouts.isEmpty() || (ru && latin);
    }();
    return result;
}

// Словари Hunspell загружаются при первой проверке (несколько МБ).
class Speller {
public:
    explicit Speller(const char* name)
    {
        const QString aff = QStringLiteral("/usr/share/hunspell/%1.aff").arg(QLatin1String(name));
        const QString dic = QStringLiteral("/usr/share/hunspell/%1.dic").arg(QLatin1String(name));
        if (QFile::exists(aff) && QFile::exists(dic)) {
            m_handle = Hunspell_create(aff.toLocal8Bit().constData(), dic.toLocal8Bit().constData());
            const char* encoding = m_handle ? Hunspell_get_dic_encoding(m_handle) : nullptr;
            m_utf8 = encoding && qstricmp(encoding, "UTF-8") == 0;
        }
    }
    ~Speller()
    {
        if (m_handle)
            Hunspell_destroy(m_handle);
    }
    bool available() const { return m_handle; }
    bool isCorrect(const QString& word) const
    {
        if (!m_handle)
            return false;
        const QByteArray bytes = m_utf8 ? word.toUtf8() : word.toLatin1();
        return Hunspell_spell(m_handle, bytes.constData()) != 0;
    }

private:
    Hunhandle* m_handle = nullptr;
    bool m_utf8 = true;
};

const Speller& russian()
{
    static const Speller s("ru_RU");
    return s;
}

const Speller& english()
{
    static const Speller s("en_US");
    return s;
}

bool isCyrillic(QChar c)
{
    return c.script() == QChar::Script_Cyrillic;
}

// Похоже на адрес сайта: схема, localhost, IP или имя с известной зоной.
bool isRealAddress(const QString& text)
{
    if (!UrlUtils::looksLikeAddress(text))
        return false;
    if (text.contains(QLatin1String("://")))
        return true;
    const QString host = text.section(QLatin1Char('/'), 0, 0).section(QLatin1Char(':'), 0, 0).toLower();
    if (host == QLatin1String("localhost") || !QHostAddress(host).isNull())
        return true;
    return knownTlds().contains(host.section(QLatin1Char('.'), -1));
}

// Доля букв в словах, найденных в словаре (слова из одной буквы не в счёт).
// -1 — проверить не по чем (нет словаря или слов).
double meaningfulness(const QString& text)
{
    static const QRegularExpression words(QStringLiteral("\\p{L}+"));
    int letters = 0, known = 0;
    auto it = words.globalMatch(text);
    while (it.hasNext()) {
        const QString word = it.next().captured().toLower();
        if (word.size() < 2)
            continue;
        const Speller& speller = isCyrillic(word.at(0)) ? russian() : english();
        if (!speller.available())
            continue;
        letters += word.size();
        if (speller.isCorrect(word))
            known += word.size();
    }
    return letters ? double(known) / letters : -1;
}

} // namespace

namespace LayoutFix {

QString convert(const QString& input)
{
    int cyr = 0, lat = 0;
    for (QChar c : input) {
        if (isCyrillic(c))
            ++cyr;
        else if (c.isLetter() && c.unicode() < 128)
            ++lat;
    }
    const bool toLatin = cyr > lat;
    const QString& from = toLatin ? kCyrillic : kLatin;
    const QString& to = toLatin ? kLatin : kCyrillic;
    QString out = input;
    for (QChar& c : out) {
        const qsizetype i = from.indexOf(c);
        if (i >= 0)
            c = to.at(i);
    }
    return out;
}

QString correct(const QString& rawInput)
{
    const QString input = rawInput.trimmed();
    if (input.isEmpty() || !hasRussianAndLatin())
        return rawInput;
    // Явная схема (https://…) или уже адрес — ничего не трогаем.
    if (isRealAddress(input))
        return rawInput;
    const QString converted = convert(input);
    if (converted == input)
        return rawInput;
    if (isRealAddress(converted))
        return converted;

    // Запрос: переведённый берём, если его слова находятся в словаре заметно
    // лучше исходных.
    static QMutex mutex; // словари загружаются однажды
    QMutexLocker lock(&mutex);
    const double original = meaningfulness(input);
    const double fixed = meaningfulness(converted);
    if (fixed >= 0.6 && fixed > original + 0.3)
        return converted;
    return rawInput;
}

} // namespace LayoutFix
