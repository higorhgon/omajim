#include "omarchyplugin.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace {

const QString PluginId = QStringLiteral("omajim.status");
const QString TrayItemId = QStringLiteral("io.github.higorhgon.Omajim");
const QString Source = QStringLiteral(":/omarchy/omajim.status");

bool writeFile(const QString &path, const QByteArray &data) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(data);
    return file.commit();
}

// Copies the widget's files where they differ; returns whether any did.
bool copyWidget(const QString &target) {
    QDir().mkpath(target);
    bool changed = false;
    const QStringList names = QDir(Source).entryList(QDir::Files);
    for (const QString &name : names) {
        QFile source(Source + "/" + name);
        if (!source.open(QIODevice::ReadOnly))
            continue;
        const QByteArray data = source.readAll();
        QFile current(target + "/" + name);
        if (current.open(QIODevice::ReadOnly) && current.readAll() == data)
            continue;
        current.close();
        changed |= writeFile(target + "/" + name, data);
    }
    return changed;
}

// The shell writes shell.json with sorted keys, as QJsonDocument does, but
// indents by two.
QByteArray formatted(const QJsonObject &object) {
    QByteArray out;
    const QList<QByteArray> lines = QJsonDocument(object).toJson(QJsonDocument::Indented).split('\n');
    for (const QByteArray &line : lines) {
        qsizetype spaces = 0;
        while (spaces < line.size() && line.at(spaces) == ' ')
            ++spaces;
        out += QByteArray(spaces / 2, ' ') + line.mid(spaces) + '\n';
    }
    // Qt opens and closes an empty array or object on two lines.
    static const QRegularExpression empty(QStringLiteral("([\\[{])\\n *([\\]}])"));
    return QString::fromUtf8(out.trimmed()).replace(empty, QStringLiteral("\\1\\2")).toUtf8() + '\n';
}

void run(const QString &command) {
    QProcess::startDetached("sh", {"-c", command});
}

}

namespace OmarchyPlugin {

Paths defaultPaths() {
    const QString home = QDir::homePath();
    return {home + "/.local/state/omarchy/current", home + "/.config/omarchy",
            QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/omajim/omarchy-bar-plugin"};
}

void install(const Paths &paths, bool runCommands) {
    if (!QDir(paths.state).exists())
        return;
    const QString pluginDir = paths.config + "/plugins/" + PluginId;
    const QString shellJson = paths.config + "/shell.json";

    if (QDir(pluginDir).exists()) {
        if (copyWidget(pluginDir) && runCommands)
            run("omarchy-shell shell rescanPlugins");
        // Installed before Omajim hid the tray icon, or by hand.
        hideTrayItem(shellJson);
        return;
    }
    // Installed once and removed since: the user's call.
    if (QFile::exists(paths.marker))
        return;
    QDir().mkpath(QFileInfo(paths.marker).absolutePath());
    if (!copyWidget(pluginDir) || !writeFile(paths.marker, {}))
        return;
    if (hideTrayItem(shellJson, true)) {
        if (runCommands)
            run("omarchy-shell shell rescanPlugins");
        return;
    }
    // No shell.json of its own: the shell runs on its defaults, which the
    // CLI knows how to extend. The tray icon is hidden in what it writes.
    if (!runCommands)
        return;
    auto *process = new QProcess;
    QObject::connect(process, &QProcess::finished, process, [process, shellJson] {
        hideTrayItem(shellJson);
        process->deleteLater();
    });
    process->start("sh", {"-c", "omarchy-shell shell rescanPlugins; omarchy plugin enable " + PluginId +
                                    " --section tray"});
}

bool hideTrayItem(const QString &shellJson, bool placeWidget) {
    QFile file(shellJson);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QJsonObject config = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    QJsonObject bar = config.value("bar").toObject();
    QJsonObject layout = bar.value("layout").toObject();
    if (layout.isEmpty())
        return false;

    bool placed = false;
    for (auto it = layout.constBegin(); it != layout.constEnd(); ++it) {
        for (const QJsonValue &entry : it.value().toArray())
            placed |= entry.toObject().value("id").toString() == PluginId;
    }
    bool changed = false;
    if (!placed && placeWidget) {
        QJsonArray tray = layout.value("tray").toArray();
        tray.append(QJsonObject{{"id", PluginId}});
        layout.insert("tray", tray);
        placed = changed = true;
    }
    // Without the widget in the bar, the tray icon is all there is.
    if (!placed)
        return true;

    for (auto it = layout.begin(); it != layout.end(); ++it) {
        QJsonArray entries = it.value().toArray();
        for (qsizetype i = 0; i < entries.size(); ++i) {
            QJsonObject entry = entries.at(i).toObject();
            if (entry.value("id").toString() != "omarchy.tray")
                continue;
            QJsonArray hidden = entry.value("hidden").toArray();
            QJsonArray pinned = entry.value("pinned").toArray();
            bool touched = false;
            if (!hidden.contains(TrayItemId)) {
                hidden.append(TrayItemId);
                touched = true;
            }
            for (qsizetype p = pinned.size() - 1; p >= 0; --p) {
                if (pinned.at(p).toString() == TrayItemId) {
                    pinned.removeAt(p);
                    touched = true;
                }
            }
            if (!touched)
                continue;
            entry.insert("hidden", hidden);
            if (entry.contains("pinned"))
                entry.insert("pinned", pinned);
            entries.replace(i, entry);
            it.value() = entries;
            changed = true;
        }
    }
    if (!changed)
        return true;
    bar.insert("layout", layout);
    config.insert("bar", bar);
    return writeFile(shellJson, formatted(config));
}

}
