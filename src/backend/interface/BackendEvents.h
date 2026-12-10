#pragma once

#include <QObject>
#include <QString>

namespace osk::backend {

// Platform-neutral QObject face of a backend. Backends that can report status or
// out-of-band lock changes inherit this, and the UI connects with typed signals:
// the backend interface stays a plain C++ interface, and the UI needs no concrete
// backend header.
class BackendEvents : public QObject {
    Q_OBJECT

public:
    explicit BackendEvents(QObject* parent = nullptr) : QObject(parent) {}

signals:
    void backendStatusChanged(const QString& status);
    void lockStatesChanged();
};

} // namespace osk::backend
