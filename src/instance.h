#pragma once

#include <QObject>

// Keeps Omajim to one copy per session: a second launch asks the running
// one to show its window, or to open the xmpp: link it was given, then
// exits.
class Instance : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.higorhgon.Omajim.Instance")

public:
    using QObject::QObject;

    // Takes the session-wide name, or, when another copy holds it, shows
    // that copy and returns false.
    bool claim(const QString &uri = {});

public slots:
    Q_SCRIPTABLE void Show() { emit showRequested(); }
    Q_SCRIPTABLE void Open(const QString &uri) { emit openRequested(uri); }

signals:
    void showRequested();
    void openRequested(const QString &uri);
};
