#include "BluetoothMonitor.h"
#include "bluezdevicefilter.hpp"
#include "logger.h"

#include <QDebug>
#include <QDBusObjectPath>
#include <QDBusMetaType>
#include <QTimer>

namespace {

QList<QVariantMap> extractDeviceProperties(const ManagedObjectList &managedObjects)
{
    QList<QVariantMap> devices;
    for (auto it = managedObjects.constBegin(); it != managedObjects.constEnd(); ++it) {
        const QMap<QString, QVariantMap> &interfaces = it.value();
        if (interfaces.contains(QStringLiteral("org.bluez.Device1"))) {
            devices.append(interfaces.value(QStringLiteral("org.bluez.Device1")));
        }
    }
    return devices;
}

} // namespace

// bluetoothd answers this sweep in milliseconds, and the watchdog repeats it, so a wedged
// bluetoothd must not hold the event loop for the 25 s D-Bus default on every tick.
static constexpr int sweepTimeoutMs = 2000;

BluetoothMonitor::BluetoothMonitor(QObject *parent)
    : QObject(parent), m_dbus(QDBusConnection::systemBus())
{
    qDBusRegisterMetaType<QDBusObjectPath>();
    qDBusRegisterMetaType<ManagedObjectList>();

    if (!m_dbus.isConnected())
    {
        LOG_WARN("Failed to connect to system D-Bus");
        return;
    }

    registerDBusService();
    checkAlreadyConnectedDevices();
}

BluetoothMonitor::~BluetoothMonitor()
{
    // The system bus is process-wide and shared with QtBluetooth/QML; do
    // NOT disconnectFromBus(name()) — that would tear down everyone else's
    // connection. Qt will clean up our signal subscription when this
    // QObject dies.
}

void BluetoothMonitor::registerDBusService()
{
    // Subscribe to PropertiesChanged but route the *whole* QDBusMessage to
    // the slot so we get the originating object path. Without QDBusMessage
    // in the slot signature, QDBusContext::message() would be unset for
    // incoming signals.
    if (!m_dbus.connect(
            QStringLiteral("org.bluez"),
            QString(),                                 // path: any BlueZ device object
            "org.freedesktop.DBus.Properties",
            "PropertiesChanged",
            this,
            SLOT(onPropertiesChanged(QDBusMessage))))
    {
        LOG_WARN("Failed to connect to D-Bus PropertiesChanged signal");
    }
}

bool BluetoothMonitor::fetchManagedObjects(ManagedObjectList &out)
{
    if (!m_dbus.isConnected()) {
        return false;
    }

    // QDBusInterface introspects the remote object from its constructor on the default 25 s
    // timeout, so setTimeout on the interface cannot bound this. Build the call directly.
    QDBusMessage request = QDBusMessage::createMethodCall(
        "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects");
    QDBusMessage reply = m_dbus.call(request, QDBus::Block, sweepTimeoutMs);

    if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty())
    {
        // Keyed on the name as well, since an error reply carrying no string reads empty.
        const QString sweepError = reply.errorName() + QStringLiteral(": ") + reply.errorMessage();
        if (sweepError != m_lastSweepError) {
            LOG_WARN("Failed to get managed objects: " << sweepError);
            m_lastSweepError = sweepError;
        }
        return false;
    }
    m_lastSweepError.clear();

    const QVariant firstArg = reply.arguments().constFirst();
    const QDBusArgument arg = firstArg.value<QDBusArgument>();
    arg >> out;
    return true;
}

void BluetoothMonitor::checkAddressAsync(const QString &macAddress, bool requireAirPodsUuid,
                                         std::function<void(bool)> callback)
{
    if (!callback) {
        return;
    }
    if (macAddress.isEmpty() || !m_dbus.isConnected()) {
        QTimer::singleShot(0, this, [cb = std::move(callback)]() { cb(false); });
        return;
    }

    QDBusMessage request = QDBusMessage::createMethodCall(
        "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects");
    auto *watcher = new QDBusPendingCallWatcher(m_dbus.asyncCall(request, sweepTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [watcher, macAddress, requireAirPodsUuid, cb = std::move(callback)](QDBusPendingCallWatcher *) {
                bool allowed = false;
                const QDBusMessage reply = watcher->reply();
                if (reply.type() != QDBusMessage::ErrorMessage && !reply.arguments().isEmpty()) {
                    const QDBusArgument arg = reply.arguments().constFirst().value<QDBusArgument>();
                    ManagedObjectList managedObjects;
                    arg >> managedObjects;
                    const QList<QVariantMap> devices = extractDeviceProperties(managedObjects);
                    allowed = requireAirPodsUuid
                                  ? BluezDeviceFilter::hasPairedAirPodsForAddress(devices, macAddress)
                                  : BluezDeviceFilter::hasPairedDeviceForAddress(devices, macAddress);
                }
                watcher->deleteLater();
                cb(allowed);
            });
}

void BluetoothMonitor::checkDevicePairedAsync(const QString &macAddress,
                                              std::function<void(bool)> callback)
{
    checkAddressAsync(macAddress, false, std::move(callback));
}

void BluetoothMonitor::checkPairedAirPodsAsync(const QString &macAddress,
                                               std::function<void(bool)> callback)
{
    checkAddressAsync(macAddress, true, std::move(callback));
}

bool BluetoothMonitor::checkAlreadyConnectedDevices()
{
    ManagedObjectList managedObjects;
    if (!fetchManagedObjects(managedObjects)) {
        return false;
    }

    bool deviceFound = false;

    for (auto it = managedObjects.constBegin(); it != managedObjects.constEnd(); ++it)
    {
        const QMap<QString, QVariantMap> &interfaces = it.value();
        if (!interfaces.contains("org.bluez.Device1")) continue;

        const QVariantMap &deviceProps = interfaces.value("org.bluez.Device1");
        if (BluezDeviceFilter::isConnectedPairedAirPods(deviceProps)) {
            QString macAddress = deviceProps["Address"].toString();
            QString deviceName = deviceProps["Name"].toString();
            emit deviceConnected(macAddress, deviceName);
            LOG_DEBUG("Found already connected AirPods: " << macAddress << " Name: " << deviceName);
            deviceFound = true;
        }
    }
    return deviceFound;
}

void BluetoothMonitor::probeDeviceConnected(const QString &macAddress, quint64 requestId)
{
    if (macAddress.isEmpty() || !m_dbus.isConnected()) {
        emit deviceConnectionProbeFinished(macAddress, requestId, false);
        return;
    }

    QDBusMessage request = QDBusMessage::createMethodCall(
        "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects");
    auto *watcher = new QDBusPendingCallWatcher(m_dbus.asyncCall(request, sweepTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, watcher, macAddress, requestId](QDBusPendingCallWatcher *) {
                bool connected = false;
                const QDBusMessage reply = watcher->reply();
                if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) {
                    LOG_WARN("Failed to query BlueZ connection state for " << macAddress
                             << ": " << reply.errorMessage());
                } else {
                    const QDBusArgument arg = reply.arguments().constFirst().value<QDBusArgument>();
                    ManagedObjectList managedObjects;
                    arg >> managedObjects;
                    const QList<QVariantMap> devices = extractDeviceProperties(managedObjects);
                    connected = BluezDeviceFilter::hasConnectedPairedAirPodsForAddress(devices, macAddress);
                }

                emit deviceConnectionProbeFinished(macAddress, requestId, connected);
                watcher->deleteLater();
            });
}

void BluetoothMonitor::onPropertiesChanged(const QDBusMessage &message)
{
    // Filter at the path level: only BlueZ Device1 objects, never the
    // chatter from systemd/UPower/networkmanager that also lives on the
    // system bus.
    const QString path = message.path();
    if (!path.startsWith("/org/bluez/")) {
        return;
    }

    const QList<QVariant> args = message.arguments();
    if (args.size() < 2) {
        return;
    }
    const QString interface = args.at(0).toString();
    if (interface != "org.bluez.Device1") {
        return;
    }

    // PropertiesChanged signature: (string interface, dict changed, array invalidated)
    const QVariantMap changedProps = qdbus_cast<QVariantMap>(args.at(1));
    if (!changedProps.contains("Connected")
        && !changedProps.contains("Paired")
        && !changedProps.contains("Bonded")) {
        return;
    }

    QDBusMessage request = QDBusMessage::createMethodCall(
        "org.bluez", path, "org.freedesktop.DBus.Properties", "GetAll");
    request << QStringLiteral("org.bluez.Device1");
    auto *watcher = new QDBusPendingCallWatcher(m_dbus.asyncCall(request, sweepTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, watcher, changedProps](QDBusPendingCallWatcher *) {
                const QDBusMessage reply = watcher->reply();
                watcher->deleteLater();
                if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) {
                    return;
                }

                const QVariantMap currentProps = qdbus_cast<QVariantMap>(reply.arguments().constFirst());
                if (currentProps.isEmpty()) {
                    return;
                }

                const auto action = BluezDeviceFilter::classifyPropertyChange(changedProps, currentProps);
                if (action == BluezDeviceFilter::PropertyChangeAction::Ignore) {
                    return;
                }

                const QString macAddress = currentProps.value("Address").toString();
                if (macAddress.isEmpty()) {
                    return;
                }
                const QString deviceName = currentProps.value("Name", QStringLiteral("Unknown")).toString();

                if (action == BluezDeviceFilter::PropertyChangeAction::Connected) {
                    emit deviceConnected(macAddress, deviceName);
                    LOG_DEBUG("AirPods device connected:" << macAddress << " Name:" << deviceName);
                } else {
                    emit deviceDisconnected(macAddress, deviceName);
                    LOG_DEBUG("AirPods device disconnected:" << macAddress << " Name:" << deviceName);
                }
            });
}
