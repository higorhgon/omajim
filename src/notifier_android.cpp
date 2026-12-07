#include "notifier.h"

#include <QCoreApplication>
#include <QJniObject>

Notifier::Notifier(QObject *parent) : QObject(parent) {}

void Notifier::notify(const QString &key, const QString &title, const QString &body) {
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
