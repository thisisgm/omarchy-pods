#ifndef L2CAPSOCKET_HPP
#define L2CAPSOCKET_HPP

#include <QBluetoothSocket>

namespace BluezDeviceFilter {

// Request BT_SECURITY_MEDIUM (Qt applies on BlueZ < 5.46; BlueZ profile socket defaults to MEDIUM on >= 5.46).
inline QBluetoothSocket *createEncryptedL2capSocket(QObject *parent = nullptr)
{
    auto *socket = new QBluetoothSocket(QBluetoothServiceInfo::L2capProtocol, parent);
    socket->setPreferredSecurityFlags(QBluetooth::Security::Encryption);
    return socket;
}

} // namespace BluezDeviceFilter

#endif // L2CAPSOCKET_HPP
