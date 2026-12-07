#pragma once

#include <QImage>
#include <QObject>
#include <QQuickImageProvider>
#include <QString>

// Minimal ISO/IEC 18004 Byte-mode QR code encoder (Error Correction Level M,
// versions 1-10, up to ~213 UTF-8 bytes) with zero external dependencies.
class QrCode {
public:
    static QImage encode(const QString &text, int scale = 8, int quietZone = 4);
};

// Serves QR codes to QML via "image://qr/<percent-encoded-text>".
class QrImageProvider : public QQuickImageProvider {
public:
    QrImageProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};

// Launches the native QR scanner on Android and emits scanned(text).
class QrScanner : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)

public:
    explicit QrScanner(QObject *parent = nullptr);
    ~QrScanner() override;

    bool available() const;
    Q_INVOKABLE void scan();

    static void deliverResult(const QString &text);
    static void deliverError(const QString &error);

signals:
    void scanned(const QString &text);
    void failed(const QString &error);
};
