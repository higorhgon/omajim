#include "idlemonitor.h"

IdleMonitor::IdleMonitor(const QList<int> &timeoutsMs, QObject *parent)
    : QObject(parent) {
    Q_UNUSED(timeoutsMs)
}

IdleMonitor::~IdleMonitor() = default;

void IdleMonitor::setIdle(int index, bool idle) {
    Q_UNUSED(index)
    Q_UNUSED(idle)
}
