#pragma once

#include <QString>
#include <optional>

// The account a computer hands a phone through a QR code, as an
// omajim://login?d=… link. The link carries the account sealed with a short
// code the computer shows beside the QR and never puts in it: a photo of
// the QR, or a camera app that opens it, gets nothing readable.
//
// Sealing: PBKDF2-HMAC-SHA256 (1,000,000 rounds, random 16-byte salt) turns
// the code into a key; HMAC-SHA256 in counter mode encrypts and a separate
// HMAC-SHA256 (truncated to 16 bytes) authenticates, encrypt-then-MAC.
namespace LoginLink {

struct Account {
    QString jid;
    QString password;
    QString host;
};

// A fresh code, 8 characters from an alphabet without look-alikes, shown
// as "ABCD-EFGH".
QString newCode();

// The link for an account sealed with a code; empty when the account is
// too long to fit in a QR code.
QString seal(const Account &account, const QString &code);

// Whether a text is an Omajim login link, sealed or not.
bool isLink(const QString &uri);

// The account in a link, opened with the code (dashes, spaces and case
// don't matter). Without it, the reason, ready for the user.
std::optional<Account> open(const QString &uri, const QString &code, QString *error = nullptr);

}
