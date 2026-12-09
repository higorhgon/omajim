#include "loginlink.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QUrl>
#include <QUrlQuery>

namespace LoginLink {

namespace {

// No 0/O, 1/I/L or U: read off a screen and typed on a phone.
constexpr char Alphabet[] = "23456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr int CodeLength = 8;
constexpr char Version = 1;
constexpr int SaltSize = 16;
constexpr int TagSize = 16;
constexpr int Rounds = 1000000;
// What QrCode::encode takes at most (version 10, level M).
constexpr int MaxLinkSize = 213;

QString tr(const char *text) {
    return QCoreApplication::translate("LoginLink", text);
}

QByteArray normalized(const QString &code) {
    QByteArray out;
    for (const QChar c : code.toUpper())
        if (c.isLetterOrNumber())
            out.append(char(c.unicode()));
    return out;
}

QByteArray hmac(const QByteArray &key, const QByteArray &data) {
    return QMessageAuthenticationCode::hash(data, key, QCryptographicHash::Sha256);
}

struct Keys {
    QByteArray encryption;
    QByteArray authentication;
};

Keys derive(const QByteArray &code, const QByteArray &salt) {
    const QByteArray master = QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, code, salt, Rounds, 32);
    return {hmac(master, "omajim login enc"), hmac(master, "omajim login mac")};
}

// HMAC-SHA256 as the block function of counter mode; the key is new for
// every salt, so the counter alone keeps the blocks apart.
QByteArray crypt(const QByteArray &key, const QByteArray &data) {
    QByteArray out = data;
    for (qsizetype i = 0; i < out.size(); i += 32) {
        QByteArray counter(4, '\0');
        const quint32 block = quint32(i / 32);
        for (int b = 0; b < 4; ++b)
            counter[b] = char(block >> (24 - 8 * b));
        const QByteArray stream = hmac(key, counter);
        for (qsizetype j = i; j < std::min(out.size(), i + 32); ++j)
            out[j] = char(out[j] ^ stream[j - i]);
    }
    return out;
}

bool sameBytes(const QByteArray &a, const QByteArray &b) {
    if (a.size() != b.size())
        return false;
    char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= char(a[i] ^ b[i]);
    return diff == 0;
}

}

QString newCode() {
    QString code;
    auto *random = QRandomGenerator::system();
    const int count = int(sizeof(Alphabet)) - 1;
    for (int i = 0; i < CodeLength; ++i) {
        if (i == CodeLength / 2)
            code += u'-';
        code += QLatin1Char(Alphabet[random->bounded(count)]);
    }
    return code;
}

QString seal(const Account &account, const QString &code) {
    QByteArray plain = account.jid.toUtf8();
    plain += '\0';
    plain += account.host.toUtf8();
    plain += '\0';
    plain += account.password.toUtf8();

    QByteArray salt(SaltSize, '\0');
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(salt.data()), SaltSize / 4);
    const Keys keys = derive(normalized(code), salt);
    QByteArray sealed = QByteArray(1, Version) + salt + crypt(keys.encryption, plain);
    sealed += hmac(keys.authentication, sealed).left(TagSize);

    const QString link = QStringLiteral("omajim://login?d=")
        + QString::fromLatin1(sealed.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    return link.size() <= MaxLinkSize ? link : QString();
}

bool isLink(const QString &uri) {
    const QUrl url(uri.trimmed());
    return url.scheme().compare(QLatin1String("omajim"), Qt::CaseInsensitive) == 0
        && url.host().compare(QLatin1String("login"), Qt::CaseInsensitive) == 0;
}

std::optional<Account> open(const QString &uri, const QString &code, QString *error) {
    auto fail = [error](const QString &why) -> std::optional<Account> {
        if (error)
            *error = why;
        return std::nullopt;
    };
    if (!isLink(uri))
        return fail(tr("That QR code isn't an Omajim account link."));
    const QString data = QUrlQuery(QUrl(uri.trimmed())).queryItemValue(QStringLiteral("d"));
    // The old links, with the password in the open, are no longer taken.
    if (data.isEmpty())
        return fail(tr("This link is from an older Omajim. Update Omajim on the computer and show the QR code again."));
    const auto decoded = QByteArray::fromBase64Encoding(data.toLatin1(),
        QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals | QByteArray::AbortOnBase64DecodingErrors);
    const QByteArray sealed = decoded.decoded;
    if (!decoded || sealed.size() < 1 + SaltSize + TagSize || sealed[0] != Version)
        return fail(tr("That QR code isn't an Omajim account link."));

    const QByteArray salt = sealed.mid(1, SaltSize);
    const QByteArray body = sealed.left(sealed.size() - TagSize);
    const Keys keys = derive(normalized(code), salt);
    if (!sameBytes(hmac(keys.authentication, body).left(TagSize), sealed.right(TagSize)))
        return fail(tr("Wrong code. Type the code shown next to the QR code on the computer."));

    const QList<QByteArray> parts = crypt(keys.encryption, body.mid(1 + SaltSize)).split('\0');
    if (parts.size() != 3 || parts[0].isEmpty() || parts[2].isEmpty())
        return fail(tr("The Omajim link is missing the account or password."));
    return Account{QString::fromUtf8(parts[0]), QString::fromUtf8(parts[2]), QString::fromUtf8(parts[1])};
}

}
