#include "notifier.h"

#include <QCoreApplication>
#include <QJniObject>
#include <QMetaObject>
#include <QPointer>

namespace {
QPointer<Notifier> g_notifier;
QString g_pendingKey;
}

Notifier::Notifier(QObject *parent) : QObject(parent) {
    g_notifier = this;
    if (!g_pendingKey.isEmpty()) {
        const QString key = g_pendingKey;
        g_pendingKey.clear();
        QMetaObject::invokeMethod(this, [this, key] { emit activated(key); }, Qt::QueuedConnection);
    }
}

void Notifier::notify(const QString &key, const QString &title, const QString &body,
                      const QString &iconPath) {
    Q_UNUSED(iconPath);
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (context.isValid()) {
        QJniObject::callStaticMethod<void>(
            "io/github/higorhgon/omajim/OmajimNotifier",
            "notify",
            "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
            context.object<jobject>(),
            QJniObject::fromString(key).object<jstring>(),
            QJniObject::fromString(title).object<jstring>(),
            QJniObject::fromString(body).object<jstring>());
    }
    emit notified();
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_higorhgon_omajim_OmajimActivity_nativeOnNotificationClicked(JNIEnv *, jclass, jstring jKey) {
    const QString key = QJniObject(jKey).toString();
    if (key.isEmpty())
        return;
    if (!g_notifier) {
        g_pendingKey = key;
        return;
    }
    QMetaObject::invokeMethod(g_notifier, [key] {
        if (g_notifier)
            emit g_notifier->activated(key);
    }, Qt::QueuedConnection);
}
