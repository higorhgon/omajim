QT += core gui network xml sql qml quick quickcontrols2
# No Windows e no macOS, bandeja e diálogo de arquivos vêm do QtWidgets.
linux:!android: QT += dbus
win32|macx: QT += widgets svg

CONFIG += c++20 release
TARGET = omajim
TEMPLATE = app

# QXMPP_ROOT points at an unpacked qxmpp package when the library isn't
# installed yet; empty means the system copy in /usr.
include(qxmpp.pri)
include(whatsapp.pri)

HEADERS += \
    src/accounts.h \
    src/avatarstore.h \
    src/backend.h \
    src/composer.h \
    src/contactmodel.h \
    src/emojicatalog.h \
    src/filepicker.h \
    src/files.h \
    src/firewall.h \
    src/gajimimport.h \
    src/history.h \
    src/linkhints.h \
    src/linkpreview.h \
    src/messagemodel.h \
    src/qrcode.h \
    src/richtext.h \
    src/rosterstore.h \
    src/searchquery.h \
    src/smileys.h \
    src/systeminsets.h \
    src/loginlink.h \
    src/textformat.h \
    src/theme.h \
    src/translator.h \
    src/updater.h \
    src/whatsappclient.h

SOURCES += \
    src/main.cpp \
    src/accounts.cpp \
    src/avatarstore.cpp \
    src/backend.cpp \
    src/backend_whatsapp.cpp \
    src/composer.cpp \
    src/contactmodel.cpp \
    src/emojicatalog.cpp \
    src/files.cpp \
    src/firewall.cpp \
    src/gajimimport.cpp \
    src/history.cpp \
    src/linkhints.cpp \
    src/linkpreview.cpp \
    src/messagemodel.cpp \
    src/qrcode.cpp \
    src/richtext.cpp \
    src/rosterstore.cpp \
    src/searchquery.cpp \
    src/smileys.cpp \
    src/systeminsets.cpp \
    src/loginlink.cpp \
    src/textformat.cpp \
    src/theme.cpp \
    src/translator.cpp \
    src/updater.cpp \
    src/whatsappclient.cpp

RESOURCES += src/resources.qrc src/themes.qrc

# A mesma interface sobre as APIs de cada sistema.
HEADERS += src/idlemonitor.h src/instance.h src/notifier.h src/secretstore.h

linux:!android {
HEADERS += src/omarchyplugin.h src/portalfilepicker.h src/tray.h
RESOURCES += src/omarchy.qrc
SOURCES += src/instance.cpp src/notifier.cpp src/omarchyplugin.cpp src/portalfilepicker.cpp src/secretstore.cpp src/tray.cpp

# Idle time from the compositor (ext-idle-notify-v1): the protocol's C code
# is generated at build time by wayland-scanner, never committed.
SOURCES += src/idlemonitor.cpp
CONFIG += link_pkgconfig
PKGCONFIG += wayland-client
WAYLAND_XML = $$system(pkg-config --variable=pkgdatadir wayland-protocols)/staging/ext-idle-notify/ext-idle-notify-v1.xml
wayland_header.input = WAYLAND_XML
wayland_header.output = ${QMAKE_FILE_BASE}-client-protocol.h
wayland_header.commands = wayland-scanner client-header ${QMAKE_FILE_IN} ${QMAKE_FILE_OUT}
wayland_header.variable_out = HEADERS
wayland_header.CONFIG += target_predeps no_link
wayland_code.input = WAYLAND_XML
wayland_code.output = ${QMAKE_FILE_BASE}-protocol.c
wayland_code.commands = wayland-scanner private-code ${QMAKE_FILE_IN} ${QMAKE_FILE_OUT}
wayland_code.variable_out = SOURCES
wayland_code.depends = ${QMAKE_FILE_BASE}-client-protocol.h
QMAKE_EXTRA_COMPILERS += wayland_header wayland_code
}

win32|macx {
HEADERS += src/widgetfilepicker.h src/widgettray.h
SOURCES += src/instance_local.cpp src/notifier_widgets.cpp src/widgetfilepicker.cpp src/widgettray.cpp
RESOURCES += src/widgets.qrc
}

macx {
TARGET = Omajim
QMAKE_TARGET_BUNDLE_PREFIX = io.github.higorhgon
SOURCES += src/idlemonitor_mac.cpp
OBJECTIVE_SOURCES += src/secretstore_mac.mm
QMAKE_CXXFLAGS += -fobjc-arc
LIBS += -framework CoreGraphics -framework Foundation -framework Security
}

win32 {
SOURCES += src/idlemonitor_win.cpp src/secretstore_win.cpp
# Gerenciador de Credenciais e GetLastInputInfo.
LIBS += -ladvapi32 -luser32 -lshell32
# Ícone do .exe; sem console atrás da janela.
RC_ICONS = packaging/windows/omajim.ico
CONFIG += windows
CONFIG -= console
}

android {
HEADERS += src/androidfilepicker.h src/androidtray.h
SOURCES += src/androidfilepicker.cpp src/idlemonitor_android.cpp src/instance_android.cpp src/notifier_android.cpp src/secretstore_android.cpp
ANDROID_PACKAGE_SOURCE_DIR = $$PWD/packaging/android
ANDROID_PACKAGE_NAME = io.github.higorhgon.omajim
ANDROID_VERSION_NAME = 1.1.19
ANDROID_VERSION_CODE = 10119
ANDROID_MIN_SDK_VERSION = 28
ANDROID_TARGET_SDK_VERSION = 35
ANDROID_OPENSSL_ROOT = $$(ANDROID_OPENSSL_ROOT)
!isEmpty(ANDROID_OPENSSL_ROOT) {
    ANDROID_EXTRA_LIBS += \
        $$ANDROID_OPENSSL_ROOT/$$ANDROID_TARGET_ARCH/libcrypto_3.so \
        $$ANDROID_OPENSSL_ROOT/$$ANDROID_TARGET_ARCH/libssl_3.so
}
}
