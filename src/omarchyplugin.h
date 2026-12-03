#pragma once

#include <QString>

// The omajim.status bar widget, which stands in for the tray icon in the
// Omarchy shell: Omajim installs it and keeps it up to date, as the Python
// Omajim did. The first install also puts it in the bar and hides the tray
// icon; once the user removes the widget it stays removed.
namespace OmarchyPlugin {

// Where Omarchy keeps things; tests pass their own.
struct Paths {
    QString state;   // ~/.local/state/omarchy/current, there only on Omarchy
    QString config;  // ~/.config/omarchy
    QString marker;  // written on the first install, so a removal sticks
};

Paths defaultPaths();

// Installs or updates the widget. runCommands false keeps the shell's CLI
// out of it, for tests.
void install(const Paths &paths, bool runCommands = true);

// With the widget in the bar the tray icon would show twice, so it's hidden
// in shell.json's omarchy.tray; placeWidget also puts the widget in the
// tray section first. Returns false when shell.json has no bar layout.
bool hideTrayItem(const QString &shellJson, bool placeWidget = false);

}
