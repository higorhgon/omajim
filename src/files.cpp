#include "files.h"

#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QLocale>

namespace Files {

QString safeFileName(const QString &offered) {
    QString name = QFileInfo(QString(offered).replace('\\', '/')).fileName().trimmed();
    name.remove(QChar(0));
    name.replace('\r', ' ');
    name.replace('\n', ' ');
    name = name.simplified();
    while (name.startsWith('.'))
        name.remove(0, 1);
    if (name.isEmpty())
        return QStringLiteral("file");
    // Stay well below the 255-byte filesystem filename limit (ENAMETOOLONG).
    if (name.toUtf8().size() > 120) {
        const QFileInfo info(name);
        QString ext = info.suffix();
        if (ext.size() > 10 || ext.contains(' '))
            ext.clear();
        QString base = ext.isEmpty() ? name : info.completeBaseName();
        const int limit = ext.isEmpty() ? 120 : 120 - ext.toUtf8().size() - 1;
        while (!base.isEmpty() && base.toUtf8().size() > limit)
            base.chop(1);
        base = base.trimmed();
        if (base.isEmpty())
            base = QStringLiteral("file");
        name = ext.isEmpty() ? base : base + QLatin1Char('.') + ext;
    }
    return name;
}

QString uniquePath(const QString &directory, const QString &fileName) {
    const QDir dir(directory);
    const QFileInfo info(fileName);
    const QString base = info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : "." + info.suffix();

    QString candidate = dir.filePath(fileName);
    // The ".part" file of a transfer in progress counts as taken too.
    for (int n = 2; QFileInfo::exists(candidate) || QFileInfo::exists(candidate + ".part"); ++n)
        candidate = dir.filePath(QStringLiteral("%1 (%2)%3").arg(base).arg(n).arg(suffix));
    return candidate;
}

QString formatSize(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeSIFormat);
}

bool drawableImage(const QString &path, int maxSide, qint64 maxPixels) {
    const QSize size = QImageReader(path).size();
    return size.isValid() && size.width() <= maxSide && size.height() <= maxSide
           && qint64(size.width()) * size.height() <= maxPixels;
}

}
