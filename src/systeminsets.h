#pragma once

#include <QObject>

// Reports real-time Android soft keyboard (IME) bottom overlap in physical pixels,
// driven directly by Android's WindowInsetsCompat so gesture-back dismissals
// always reset it to 0 reliably. Always 0 on desktop platforms.
class SystemInsets : public QObject {
    Q_OBJECT
    Q_PROPERTY(int imeBottom READ imeBottom NOTIFY imeBottomChanged)

public:
    explicit SystemInsets(QObject *parent = nullptr);
    ~SystemInsets() override;

    int imeBottom() const { return m_imeBottom; }
    static void setImeBottom(int px);

signals:
    void imeBottomChanged();

private:
    int m_imeBottom = 0;
};
