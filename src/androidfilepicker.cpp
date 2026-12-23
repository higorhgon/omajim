#include "androidfilepicker.h"

#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QMetaObject>

namespace {
AndroidFilePicker *g_picker = nullptr;
}

AndroidFilePicker::AndroidFilePicker(QObject *parent) : FilePicker(parent) {
    g_picker = this;
}

AndroidFilePicker::~AndroidFilePicker() {
    if (g_picker == this)
        g_picker = nullptr;
}

void AndroidFilePicker::openFile(const QString &title) {
    Q_UNUSED(title)
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid()) {
        emit failed(tr("Couldn't open the file picker."));
        return;
    }
    const jboolean started = QJniObject::callStaticMethod<jboolean>(
        "io/github/higorhgon/omajim/OmajimFilePicker",
        "openFile",
        "(Landroid/app/Activity;)Z",
        activity.object<jobject>());
    if (!started)
        emit failed(tr("Couldn't open the file picker."));
}

void AndroidFilePicker::openFiles(const QString &title) {
    Q_UNUSED(title)
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid()) {
        emit failed(tr("Couldn't open the file picker."));
        return;
    }
    const jboolean started = QJniObject::callStaticMethod<jboolean>(
        "io/github/higorhgon/omajim/OmajimFilePicker",
        "openFiles",
        "(Landroid/app/Activity;)Z",
        activity.object<jobject>());
    if (!started)
        emit failed(tr("Couldn't open the file picker."));
}

void AndroidFilePicker::deliverPicked(const QString &path) {
    if (!g_picker)
        return;
    QMetaObject::invokeMethod(g_picker, [path] {
        if (g_picker)
            emit g_picker->picked(path);
    }, Qt::QueuedConnection);
}

void AndroidFilePicker::deliverPickedMultiple(const QStringList &paths) {
    if (!g_picker)
        return;
    QMetaObject::invokeMethod(g_picker, [paths] {
        if (g_picker)
            emit g_picker->pickedMultiple(paths);
    }, Qt::QueuedConnection);
}

void AndroidFilePicker::deliverFailed(const QString &error) {
    if (!g_picker)
        return;
    QMetaObject::invokeMethod(g_picker, [error] {
        if (g_picker)
            emit g_picker->failed(error);
    }, Qt::QueuedConnection);
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_higorhgon_omajim_OmajimFilePicker_nativeOnPicked(JNIEnv *env, jclass, jstring value) {
    const char *chars = value ? env->GetStringUTFChars(value, nullptr) : nullptr;
    const QString path = chars ? QString::fromUtf8(chars) : QString();
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    AndroidFilePicker::deliverPicked(path);
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_higorhgon_omajim_OmajimFilePicker_nativeOnPickedMultiple(JNIEnv *env, jclass, jstring value) {
    const char *chars = value ? env->GetStringUTFChars(value, nullptr) : nullptr;
    const QString joined = chars ? QString::fromUtf8(chars) : QString();
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    const QStringList paths = joined.isEmpty() ? QStringList{} : joined.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    AndroidFilePicker::deliverPickedMultiple(paths);
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_higorhgon_omajim_OmajimFilePicker_nativeOnFailed(JNIEnv *env, jclass, jstring value) {
    const char *chars = value ? env->GetStringUTFChars(value, nullptr) : nullptr;
    const QString error = chars ? QString::fromUtf8(chars) : QString();
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    AndroidFilePicker::deliverFailed(error);
}
