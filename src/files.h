#pragma once

#include <QString>

namespace Files {

// A name a contact sent is only a suggestion: strip anything that would
// leave the download directory or hide the file.
QString safeFileName(const QString &offered);

// The first free "name.ext", "name (2).ext", ... in the directory, so a
// received file never replaces one that is already there.
QString uniquePath(const QString &directory, const QString &fileName);

// "1.4 MB", in the current locale's number format.
QString formatSize(qint64 bytes);

// Whether a picture is small enough to draw, from its header alone: a file
// of a few kilobytes can claim to be 50000 pixels a side, and drawing that
// would take gigabytes. Gajim 2.7 turns such previews down too.
bool drawableImage(const QString &path, int maxSide = 16384, qint64 maxPixels = 50'000'000);

}
