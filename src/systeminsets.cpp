#include "systeminsets.h"

#include <QMetaObject>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#endif

namespace {
SystemInsets *g_insets = nullptr;
int g_lastImeBottom = 0;
}

SystemInsets::SystemInsets(QObject *parent) : QObject(parent), m_imeBottom(g_lastImeBottom) {
    g_insets = this;
}

SystemInsets::~SystemInsets() {
    if (g_insets == this)
        g_insets = nullptr;
}

void SystemInsets::setImeBottom(int px) {
    const int clamped = px > 0 ? px : 0;
    g_lastImeBottom = clamped;
    if (!g_insets)
        return;
    QMetaObject::invokeMethod(g_insets, [clamped] {
        if (!g_insets || g_insets->m_imeBottom == clamped)
            return;
        g_insets->m_imeBottom = clamped;
        emit g_insets->imeBottomChanged();
    }, Qt::QueuedConnection);
}

#ifdef Q_OS_ANDROID
extern "C" JNIEXPORT void JNICALL
Java_io_github_higorhgon_omajim_OmajimActivity_nativeOnImeInsetChanged(JNIEnv *, jclass, jint px) {
    SystemInsets::setImeBottom(int(px));
}
#endif
