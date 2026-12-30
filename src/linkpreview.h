#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>
#include <QVariantMap>

// The card under a message with a link: the page's title, a line of
// description, the site's name, and a picture, read from the Open Graph
// tags of its head (og:title and the others), as Gajim and WhatsApp show.
namespace LinkPreview {

struct Info {
    QString url;
    QString title;
    QString description;
    QString site;
    // Where the page says its picture is; once fetched, a local file.
    QString image;

    bool isEmpty() const { return title.isEmpty() && description.isEmpty(); }
};

// The first web link of a message (http or https; a bare www. gets
// https://), the one the card is for; "" when it has none.
QString firstWebLink(const QString &text);

// Whether a link may be fetched for its card: a web address on a host of
// the internet, not this computer or the local network, where a contact
// could reach something of ours through the request.
bool isFetchable(const QUrl &url);

// The card a page's HTML makes, its relative picture taken from the page's
// address. The charset comes from the Content-Type header when it says one,
// or from the page's own <meta>; UTF-8 otherwise.
Info parse(const QByteArray &html, const QUrl &page, const QByteArray &contentType = {});

// To and from the cache file a card is kept in.
QByteArray toJson(const Info &info);
Info fromJson(const QByteArray &json);

// For the conversation: {url, title, description, site, image}, the
// image as a file URL; empty when the card has nothing to show.
QVariantMap toMap(const Info &info);

}
