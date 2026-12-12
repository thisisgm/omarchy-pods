#include <QtTest>
#include <QBluetoothSocket>
#include "bluezdevicefilter.hpp"

class TestBluezDeviceFilter : public QObject
{
    Q_OBJECT

private:
    static QVariantMap makeProps(bool withUuid, bool hasPaired, bool paired,
                                 bool hasBonded, bool bonded, bool connected)
    {
        QVariantMap props;
        props.insert(QStringLiteral("Address"), QStringLiteral("AA:BB:CC:DD:EE:FF"));
        props.insert(QStringLiteral("Name"), QStringLiteral("AirPods Pro"));
        if (withUuid) {
            props.insert(QStringLiteral("UUIDs"),
                         QStringList{QString::fromLatin1(BluezDeviceFilter::aapServiceUuid)});
        } else {
            props.insert(QStringLiteral("UUIDs"),
                         QStringList{QStringLiteral("0000110b-0000-1000-8000-00805f9b34fb")});
        }
        if (hasPaired) {
            props.insert(QStringLiteral("Paired"), paired);
        }
        if (hasBonded) {
            props.insert(QStringLiteral("Bonded"), bonded);
        }
        props.insert(QStringLiteral("Connected"), connected);
        return props;
    }

private slots:
    void rejectsUnpairedDeviceWithAapUuid()
    {
        const QVariantMap props = makeProps(true, true, false, false, false, true);
        QVERIFY(!BluezDeviceFilter::isPairedAndBonded(props));
        QVERIFY(!BluezDeviceFilter::isTrustedAirPodsDevice(props));
        QVERIFY(!BluezDeviceFilter::isConnectedPairedAirPods(props));
    }

    void rejectsMissingPairedProperty()
    {
        const QVariantMap props = makeProps(true, false, false, false, false, true);
        QVERIFY(!BluezDeviceFilter::isPairedAndBonded(props));
        QVERIFY(!BluezDeviceFilter::isTrustedAirPodsDevice(props));
    }

    void rejectsPairedButUnbondedDevice()
    {
        const QVariantMap props = makeProps(true, true, true, true, false, true);
        QVERIFY(!BluezDeviceFilter::isPairedAndBonded(props));
        QVERIFY(!BluezDeviceFilter::isTrustedAirPodsDevice(props));
        QVERIFY(!BluezDeviceFilter::isConnectedPairedAirPods(props));
    }

    void acceptsPairedWithoutBondedOnOlderBluez()
    {
        const QVariantMap props = makeProps(true, true, true, false, false, true);
        QVERIFY(BluezDeviceFilter::isPairedAndBonded(props));
        QVERIFY(BluezDeviceFilter::isTrustedAirPodsDevice(props));
        QVERIFY(BluezDeviceFilter::isConnectedPairedAirPods(props));
    }

    void acceptsPairedAndBondedOnNewerBluez()
    {
        const QVariantMap props = makeProps(true, true, true, true, true, true);
        QVERIFY(BluezDeviceFilter::isPairedAndBonded(props));
        QVERIFY(BluezDeviceFilter::isTrustedAirPodsDevice(props));
        QVERIFY(BluezDeviceFilter::isConnectedPairedAirPods(props));
    }

    void matchesUuidCaseInsensitively()
    {
        QVariantMap props = makeProps(false, true, true, true, true, true);
        props.insert(QStringLiteral("UUIDs"),
                     QStringList{QStringLiteral("74EC2172-0BAD-4D01-8F77-997B2BE0722A")});
        QVERIFY(BluezDeviceFilter::hasAirPodsUuid(props));
        QVERIFY(BluezDeviceFilter::isConnectedPairedAirPods(props));
    }

    void rejectsNonAirPodsDevice()
    {
        const QVariantMap props = makeProps(false, true, true, true, true, true);
        QVERIFY(!BluezDeviceFilter::hasAirPodsUuid(props));
        QVERIFY(!BluezDeviceFilter::isTrustedAirPodsDevice(props));
        QVERIFY(!BluezDeviceFilter::isConnectedPairedAirPods(props));
    }

    void rejectsMissingAddressOrName()
    {
        QVariantMap noAddr = makeProps(true, true, true, true, true, true);
        noAddr.remove(QStringLiteral("Address"));
        QVERIFY(!BluezDeviceFilter::isConnectedPairedAirPods(noAddr));

        QVariantMap noName = makeProps(true, true, true, true, true, true);
        noName.remove(QStringLiteral("Name"));
        QVERIFY(!BluezDeviceFilter::isConnectedPairedAirPods(noName));
    }

    void classifyPropertyChangeMatrix()
    {
        using Action = BluezDeviceFilter::PropertyChangeAction;

        // Unpaired device connecting must be ignored.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Connected"), true}},
                     makeProps(true, true, false, false, false, true)),
                 Action::Ignore);

        // Paired but unbonded device connecting must be ignored.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Connected"), true}},
                     makeProps(true, true, true, true, false, true)),
                 Action::Ignore);

        // Paired + bonded device connecting emits Connected.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Connected"), true}},
                     makeProps(true, true, true, true, true, true)),
                 Action::Connected);

        // First-time pairing completing after Connected=true emits Connected.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Paired"), true}},
                     makeProps(true, true, true, false, false, true)),
                 Action::Connected);
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Bonded"), true}},
                     makeProps(true, true, true, true, true, true)),
                 Action::Connected);

        // Pairing completed while disconnected stays ignored.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Paired"), true}},
                     makeProps(true, true, true, true, true, false)),
                 Action::Ignore);

        // Unpairing or unbonding while connected emits Disconnected.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Paired"), false}},
                     makeProps(true, true, false, true, false, true)),
                 Action::Disconnected);
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Bonded"), false}},
                     makeProps(true, true, true, true, false, true)),
                 Action::Disconnected);

        // Disconnect after unpair still emits Disconnected so cleanup runs.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Connected"), false}},
                     makeProps(true, true, false, false, false, false)),
                 Action::Disconnected);

        // Mid-pairing (Paired=true while Bonded is still false) stays ignored until bonded.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Paired"), true}},
                     makeProps(true, true, true, true, false, true)),
                 Action::Ignore);

        // Spoofed or stale signals disagreeing with live BlueZ state are ignored.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Connected"), true}},
                     makeProps(true, true, true, true, true, false)),
                 Action::Ignore);
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Connected"), false}},
                     makeProps(true, true, true, true, true, true)),
                 Action::Ignore);
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Paired"), false}},
                     makeProps(true, true, true, true, true, true)),
                 Action::Ignore);

        // Unrelated property changes and non-AirPods devices are ignored.
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("RSSI"), -42}},
                     makeProps(true, true, true, true, true, true)),
                 Action::Ignore);
        QCOMPARE(BluezDeviceFilter::classifyPropertyChange(
                     {{QStringLiteral("Connected"), true}},
                     makeProps(false, true, true, true, true, true)),
                 Action::Ignore);
    }

    void l2capSocketAcceptsEncryptionSecurityFlag()
    {
        QBluetoothSocket socket(QBluetoothServiceInfo::L2capProtocol);
        socket.setPreferredSecurityFlags(QBluetooth::Security::Encryption);
        QCOMPARE(socket.preferredSecurityFlags(), QBluetooth::SecurityFlags(QBluetooth::Security::Encryption));
    }
};

QTEST_GUILESS_MAIN(TestBluezDeviceFilter)
#include "tst_bluezdevicefilter.moc"
