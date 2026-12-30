#include "linkpreview.h"

#include "textformat.h"

#include <QHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringDecoder>

namespace LinkPreview {

QString firstWebLink(const QString &text) {
    for (const auto &[start, end] : TextFormat::links(text)) {
        const QString link = text.mid(start, end - start);
        if (link.startsWith(QLatin1String("www."), Qt::CaseInsensitive))
            return QStringLiteral("https://") + link;
        if (link.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
            || link.startsWith(QLatin1String("https://"), Qt::CaseInsensitive))
            return link;
    }
    return {};
}

bool isFetchable(const QUrl &url) {
    if (!url.isValid() || (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https")))
        return false;
    const QString host = url.host().toLower();
    if (host.isEmpty() || host == QLatin1String("localhost"))
        return false;
    QHostAddress address;
    if (address.setAddress(host)) {
        return !(address.isLoopback() || address.isPrivateUse() || address.isLinkLocal()
                 || address.isSiteLocal() || address.isUniqueLocalUnicast() || address.isNull()
                 || address.isBroadcast() || address.isMulticast()
                 || address.isInSubnet(QHostAddress(QStringLiteral("0.0.0.0")), 8)
                 || address.isInSubnet(QHostAddress(QStringLiteral("100.64.0.0")), 10));
    }
    // A name without a dot, or of a local domain, is on the network here.
    static const QStringList local{".local", ".localhost", ".lan", ".home", ".internal", ".arpa"};
    if (!host.contains(QLatin1Char('.')))
        return false;
    for (const QString &suffix : local) {
        if (host.endsWith(suffix))
            return false;
    }
    return true;
}

// &amp;, &#39;, &#x2014; and the few named ones pages use in their tags.
static QString decodeEntities(const QString &text) {
    static const QHash<QString, QString> named{
        {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "},
        {"ndash", "–"}, {"mdash", "—"}, {"hellip", "…"}, {"laquo", "«"}, {"raquo", "»"},
        {"lsquo", "‘"}, {"rsquo", "’"}, {"ldquo", "“"}, {"rdquo", "”"}, {"middot", "·"},
        {"bull", "•"}, {"copy", "©"}, {"reg", "®"}, {"trade", "™"},
        // Latin-1's, the accents of most languages written with it.
        {"iexcl", "¡"}, {"cent", "¢"}, {"pound", "£"}, {"curren", "¤"}, {"yen", "¥"}, {"brvbar", "¦"},
        {"sect", "§"}, {"uml", "¨"}, {"ordf", "ª"}, {"not", "¬"}, {"shy", "­"}, {"macr", "¯"}, {"deg", "°"},
        {"plusmn", "±"}, {"sup2", "²"}, {"sup3", "³"}, {"acute", "´"}, {"micro", "µ"}, {"para", "¶"},
        {"cedil", "¸"}, {"sup1", "¹"}, {"ordm", "º"}, {"frac14", "¼"}, {"frac12", "½"}, {"frac34", "¾"},
        {"iquest", "¿"}, {"Agrave", "À"}, {"Aacute", "Á"}, {"Acirc", "Â"}, {"Atilde", "Ã"}, {"Auml", "Ä"},
        {"Aring", "Å"}, {"AElig", "Æ"}, {"Ccedil", "Ç"}, {"Egrave", "È"}, {"Eacute", "É"}, {"Ecirc", "Ê"},
        {"Euml", "Ë"}, {"Igrave", "Ì"}, {"Iacute", "Í"}, {"Icirc", "Î"}, {"Iuml", "Ï"}, {"ETH", "Ð"},
        {"Ntilde", "Ñ"}, {"Ograve", "Ò"}, {"Oacute", "Ó"}, {"Ocirc", "Ô"}, {"Otilde", "Õ"}, {"Ouml", "Ö"},
        {"times", "×"}, {"Oslash", "Ø"}, {"Ugrave", "Ù"}, {"Uacute", "Ú"}, {"Ucirc", "Û"}, {"Uuml", "Ü"},
        {"Yacute", "Ý"}, {"THORN", "Þ"}, {"szlig", "ß"}, {"agrave", "à"}, {"aacute", "á"}, {"acirc", "â"},
        {"atilde", "ã"}, {"auml", "ä"}, {"aring", "å"}, {"aelig", "æ"}, {"ccedil", "ç"}, {"egrave", "è"},
        {"eacute", "é"}, {"ecirc", "ê"}, {"euml", "ë"}, {"igrave", "ì"}, {"iacute", "í"}, {"icirc", "î"},
        {"iuml", "ï"}, {"eth", "ð"}, {"ntilde", "ñ"}, {"ograve", "ò"}, {"oacute", "ó"}, {"ocirc", "ô"},
        {"otilde", "õ"}, {"ouml", "ö"}, {"divide", "÷"}, {"oslash", "ø"}, {"ugrave", "ù"}, {"uacute", "ú"},
        {"ucirc", "û"}, {"uuml", "ü"}, {"yacute", "ý"}, {"thorn", "þ"}, {"yuml", "ÿ"}};
    static const QRegularExpression entity(QStringLiteral("&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[a-zA-Z][a-zA-Z0-9]{1,7});"));
    QString out;
    qsizetype last = 0;
    auto it = entity.globalMatch(text);
    while (it.hasNext()) {
        const auto match = it.next();
        out += QStringView(text).mid(last, match.capturedStart() - last);
        const QString name = match.captured(1);
        QString replacement = match.captured(0);
        if (name.startsWith(QLatin1Char('#'))) {
            bool ok = false;
            const uint code = name.startsWith(QLatin1String("#x"), Qt::CaseInsensitive)
                ? name.mid(2).toUInt(&ok, 16) : name.mid(1).toUInt(&ok, 10);
            if (ok && code > 0 && code <= 0x10FFFF && !(code >= 0xD800 && code <= 0xDFFF)) {
                const char32_t c = code;
                replacement = QString::fromUcs4(&c, 1);
            }
        } else if (named.contains(name)) {
            // Case counts: &Atilde; is Ã, &atilde; ã.
            replacement = named.value(name);
        }
        out += replacement;
        last = match.capturedEnd();
    }
    out += QStringView(text).mid(last);
    return out;
}

static QString clean(const QString &text, qsizetype limit) {
    QString value = decodeEntities(text).simplified();
    if (value.size() > limit)
        value = value.left(limit - 1).trimmed() + QStringLiteral("…");
    return value;
}

Info parse(const QByteArray &html, const QUrl &page, const QByteArray &contentType) {
    const QByteArray data = html.left(1024 * 1024);
    QStringDecoder decoder;
    static const QRegularExpression charsetPattern(QStringLiteral("charset\\s*=\\s*\"?([A-Za-z0-9._:-]+)"),
                                                   QRegularExpression::CaseInsensitiveOption);
    const auto charset = charsetPattern.match(QString::fromLatin1(contentType));
    if (charset.hasMatch())
        decoder = QStringDecoder(charset.captured(1).toLatin1().constData());
    if (!decoder.isValid())
        decoder = QStringDecoder::decoderForHtml(data);
    if (!decoder.isValid())
        decoder = QStringDecoder(QStringDecoder::Utf8);
    QString text = decoder.decode(data);
    // The tags are in the head; the body can quote others of its own.
    const qsizetype headEnd = text.indexOf(QLatin1String("</head"), 0, Qt::CaseInsensitive);
    if (headEnd > 0)
        text.truncate(headEnd);

    QHash<QString, QString> tags;
    static const QRegularExpression metaPattern(QStringLiteral("<meta\\b([^>]*)>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression attributePattern(
        QStringLiteral("([a-zA-Z_:-]+)\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s\"'>]+))"));
    auto metas = metaPattern.globalMatch(text);
    while (metas.hasNext()) {
        const QString attributes = metas.next().captured(1);
        QString key, content;
        auto it = attributePattern.globalMatch(attributes);
        while (it.hasNext()) {
            const auto attribute = it.next();
            const QString name = attribute.captured(1).toLower();
            const QString value = attribute.captured(2) + attribute.captured(3) + attribute.captured(4);
            if (name == QLatin1String("property") || name == QLatin1String("name") || name == QLatin1String("itemprop"))
                key = value.trimmed().toLower();
            else if (name == QLatin1String("content"))
                content = value;
        }
        if (!key.isEmpty() && !content.trimmed().isEmpty() && !tags.contains(key))
            tags.insert(key, content);
    }
    const auto first = [&tags](std::initializer_list<const char *> keys) {
        for (const char *key : keys) {
            const QString value = tags.value(QString::fromLatin1(key));
            if (!value.trimmed().isEmpty())
                return value;
        }
        return QString();
    };

    Info info;
    info.url = page.toString();
    info.title = clean(first({"og:title", "twitter:title"}), 200);
    if (info.title.isEmpty()) {
        static const QRegularExpression titlePattern(QStringLiteral("<title[^>]*>([^<]*)</title"),
                                                     QRegularExpression::CaseInsensitiveOption);
        info.title = clean(titlePattern.match(text).captured(1), 200);
    }
    info.description = clean(first({"og:description", "twitter:description", "description"}), 300);
    info.site = clean(first({"og:site_name", "application-name"}), 80);
    if (info.site.isEmpty()) {
        info.site = page.host();
        if (info.site.startsWith(QLatin1String("www.")))
            info.site = info.site.mid(4);
    }
    const QString image = decodeEntities(first({"og:image:secure_url", "og:image:url", "og:image",
                                                "twitter:image", "twitter:image:src"}).trimmed());
    if (!image.isEmpty()) {
        const QUrl resolved = page.resolved(QUrl(image));
        if (resolved.scheme() == QLatin1String("http") || resolved.scheme() == QLatin1String("https"))
            info.image = resolved.toString();
    }
    return info;
}

QByteArray toJson(const Info &info) {
    return QJsonDocument(QJsonObject{{"url", info.url}, {"title", info.title}, {"description", info.description},
                                     {"site", info.site}, {"image", info.image}})
        .toJson(QJsonDocument::Compact);
}

Info fromJson(const QByteArray &json) {
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    Info info;
    info.url = object.value("url").toString();
    info.title = object.value("title").toString();
    info.description = object.value("description").toString();
    info.site = object.value("site").toString();
    info.image = object.value("image").toString();
    return info;
}

QVariantMap toMap(const Info &info) {
    if (info.isEmpty())
        return {};
    return {{"url", info.url}, {"title", info.title}, {"description", info.description}, {"site", info.site},
            {"image", info.image.isEmpty() ? QString() : QUrl::fromLocalFile(info.image).toString()}};
}

}
