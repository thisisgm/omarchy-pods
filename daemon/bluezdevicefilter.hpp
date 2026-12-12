#ifndef BLUEZDEVICEFILTER_HPP
#define BLUEZDEVICEFILTER_HPP

#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace BluezDeviceFilter {

inline constexpr const char *aapServiceUuid = "74ec2172-0bad-4d01-8f77-997b2be0722a";

enum class PropertyChangeAction {
    Ignore,
    Connected,
    Disconnected,
};

inline bool hasAirPodsUuid(const QVariantMap &props)
{
    const QStringList uuids = props.value(QStringLiteral("UUIDs")).toStringList();
    return uuids.contains(QString::fromLatin1(aapServiceUuid), Qt::CaseInsensitive);
}

// Require Paired=true, and reject Bonded=false on BlueZ 5.65+ while allowing BlueZ <= 5.64 where Bonded is absent.
inline bool isPairedAndBonded(const QVariantMap &props)
{
    if (!props.value(QStringLiteral("Paired")).toBool()) {
        return false;
    }
    if (props.contains(QStringLiteral("Bonded")) && !props.value(QStringLiteral("Bonded")).toBool()) {
        return false;
    }
    return true;
}

inline bool isTrustedAirPodsDevice(const QVariantMap &props)
{
    return hasAirPodsUuid(props) && isPairedAndBonded(props);
}

inline bool isConnectedPairedAirPods(const QVariantMap &props)
{
    if (!props.contains(QStringLiteral("Address")) || !props.contains(QStringLiteral("Name"))) {
        return false;
    }
    return isTrustedAirPodsDevice(props) && props.value(QStringLiteral("Connected")).toBool();
}

inline PropertyChangeAction classifyPropertyChange(const QVariantMap &changedProps,
                                                   const QVariantMap &currentProps)
{
    const bool connectedChanged = changedProps.contains(QStringLiteral("Connected"));
    const bool pairedChanged = changedProps.contains(QStringLiteral("Paired"));
    const bool bondedChanged = changedProps.contains(QStringLiteral("Bonded"));
    if (!connectedChanged && !pairedChanged && !bondedChanged) {
        return PropertyChangeAction::Ignore;
    }
    if (!hasAirPodsUuid(currentProps)) {
        return PropertyChangeAction::Ignore;
    }

    const bool connectedTrue = connectedChanged && changedProps.value(QStringLiteral("Connected")).toBool();
    const bool connectedFalse = connectedChanged && !changedProps.value(QStringLiteral("Connected")).toBool();
    const bool pairedTrue = pairedChanged && changedProps.value(QStringLiteral("Paired")).toBool();
    const bool pairedFalse = pairedChanged && !changedProps.value(QStringLiteral("Paired")).toBool();
    const bool bondedTrue = bondedChanged && changedProps.value(QStringLiteral("Bonded")).toBool();
    const bool bondedFalse = bondedChanged && !changedProps.value(QStringLiteral("Bonded")).toBool();

    const bool nowConnected = currentProps.value(QStringLiteral("Connected")).toBool();
    const bool nowPaired = currentProps.value(QStringLiteral("Paired")).toBool();
    const bool nowUnbonded = currentProps.contains(QStringLiteral("Bonded"))
                             && !currentProps.value(QStringLiteral("Bonded")).toBool();

    if ((pairedFalse && !nowPaired) || (bondedFalse && nowUnbonded) || (connectedFalse && !nowConnected)) {
        return PropertyChangeAction::Disconnected;
    }

    // Decide connect from live BlueZ state so stale or spoofed signals cannot trigger a dial.
    if ((connectedTrue || pairedTrue || bondedTrue) && nowConnected && isPairedAndBonded(currentProps)) {
        return PropertyChangeAction::Connected;
    }
    return PropertyChangeAction::Ignore;
}

} // namespace BluezDeviceFilter

#endif // BLUEZDEVICEFILTER_HPP
