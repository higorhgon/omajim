#include "searchquery.h"

#include <QRegularExpression>
#include <QTimeZone>

namespace {

// A day or a month the filter names: [first, end) as local days.
struct Span {
    QDate first;
    QDate end;
    bool isValid() const { return first.isValid() && end.isValid(); }
};

Span spanOf(const QString &value, const QDate &today) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("today") || v == QLatin1String("hoje"))
        return {today, today.addDays(1)};
    if (v == QLatin1String("yesterday") || v == QLatin1String("ontem"))
        return {today.addDays(-1), today};
    static const QRegularExpression iso(QStringLiteral("^(\\d{4})-(\\d{1,2})(?:-(\\d{1,2}))?$"));
    static const QRegularExpression local(QStringLiteral("^(\\d{1,2})/(\\d{1,2})(?:/(\\d{4}))?$"));
    if (const auto m = iso.match(v); m.hasMatch()) {
        const int year = m.captured(1).toInt(), month = m.captured(2).toInt();
        if (m.captured(3).isEmpty()) {
            const QDate first(year, month, 1);
            return {first, first.isValid() ? first.addMonths(1) : QDate()};
        }
        const QDate day(year, month, m.captured(3).toInt());
        return {day, day.isValid() ? day.addDays(1) : QDate()};
    }
    if (const auto m = local.match(v); m.hasMatch()) {
        const int year = m.captured(3).isEmpty() ? today.year() : m.captured(3).toInt();
        const QDate day(year, m.captured(2).toInt(), m.captured(1).toInt());
        return {day, day.isValid() ? day.addDays(1) : QDate()};
    }
    return {};
}

QDateTime startOf(const QDate &day) {
    return QDateTime(day, QTime(0, 0), QTimeZone::LocalTime).toUTC();
}

}

SearchQuery SearchQuery::parse(const QString &input, const QDate &today) {
    SearchQuery query;
    QStringList words;
    // key:value, key:"a value", or a plain word.
    static const QRegularExpression token(QStringLiteral("([^\\s:\"]+):(?:\"([^\"]*)\"?|(\\S*))|\"([^\"]*)\"?|(\\S+)"));
    auto it = token.globalMatch(input);
    while (it.hasNext()) {
        const auto match = it.next();
        if (match.captured(1).isEmpty()) {
            const QString word = match.hasCaptured(4) ? match.captured(4) : match.captured(5);
            if (!word.trimmed().isEmpty())
                words << word;
            continue;
        }
        const QString key = match.captured(1).toLower();
        const QString value = match.hasCaptured(2) ? match.captured(2) : match.captured(3);
        bool used = !value.trimmed().isEmpty();
        if (used && (key == QLatin1String("from") || key == QLatin1String("de"))) {
            query.from << value.trimmed();
        } else if (used && (key == QLatin1String("has") || key == QLatin1String("tem"))) {
            const QString what = value.toLower();
            if (what == QLatin1String("file") || what == QLatin1String("arquivo"))
                query.file = true;
            else if (what == QLatin1String("link"))
                query.link = true;
            else
                used = false;
        } else if (used) {
            const Span span = spanOf(value, today);
            if (!span.isValid()) {
                used = false;
            } else if (key == QLatin1String("during") || key == QLatin1String("em") || key == QLatin1String("on")) {
                query.after = startOf(span.first);
                query.before = startOf(span.end);
            } else if (key == QLatin1String("before") || key == QLatin1String("antes")) {
                query.before = startOf(span.first);
            } else if (key == QLatin1String("after") || key == QLatin1String("depois")) {
                query.after = startOf(span.end);
            } else {
                used = false;
            }
        }
        // Anything else with a colon, as a link or "12:30", is words.
        if (!used)
            words << match.captured(0);
    }
    query.text = words.join(QLatin1Char(' '));
    return query;
}
