#pragma once

#include <QDate>
#include <QDateTime>
#include <QString>
#include <QStringList>

// A search of the history with Gajim's filters among its words, in English
// or Portuguese: from:ana (de:), during:2026-12-25 or a month, 2026-12
// (em:), before: (antes:) and after: (depois:) a day, and has:file or
// has:link (tem:arquivo, tem:link). Dates also go as 25/12/2026, or 25/12
// for this year. A name with spaces goes in quotes: from:"Ana Maria".
struct SearchQuery {
    // The words left, to be found in the text.
    QString text;
    // Whoever wrote it: any of these, in part of their name.
    QStringList from;
    // From when (inclusive) and until when (exclusive), in UTC; invalid for
    // no bound.
    QDateTime after;
    QDateTime before;
    bool file = false;
    bool link = false;

    bool hasFilters() const {
        return !from.isEmpty() || after.isValid() || before.isValid() || file || link;
    }
    bool isEmpty() const { return text.trimmed().isEmpty() && !hasFilters(); }

    // Days are the local ones; today, to tell the year of a date without one.
    static SearchQuery parse(const QString &input, const QDate &today = QDate::currentDate());
};
