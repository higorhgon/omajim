#pragma once

#include "filepicker.h"

class AndroidFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit AndroidFilePicker(QObject *parent = nullptr);
    ~AndroidFilePicker() override;

    void openFile(const QString &title) override;
    void openFiles(const QString &title) override;

    static void deliverPicked(const QString &path);
    static void deliverPickedMultiple(const QStringList &paths);
    static void deliverFailed(const QString &error);
};
