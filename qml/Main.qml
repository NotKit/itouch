// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
import QtQuick 2.12
import Ikpanel 1.0

Rectangle {
    id: root
    color: "black"
    width: 390; height: 844
    // Sizes in units of a 400-wide portrait screen.
    readonly property real u: Math.max(1, Math.min(width, height) / 400)

    // No system yet: the guide; the panel once there is one.
    readonly property bool guide: !setup.hasSystem || install.phase === "running"

    SetupGuide {
        anchors.fill: parent
        visible: root.guide
        u: root.u
    }

    Item {
        anchors.fill: parent
        visible: !root.guide

        Panel {
            id: panel
            anchors.fill: parent
            focus: !root.guide
            remote: setup.tv
            visible: ios.connected
            onMenuRequested: menu.visible = true
        }

        // iOS turned its panel off (no lock screen, so this is only the idle dim): a tap wakes it.
        MouseArea {
            anchors.fill: parent
            visible: ios.connected && !ios.panelOn
            onClicked: panel.pressSide()
        }

        // Nothing to show yet: iOS is not running, or it is booting.
        Column {
            anchors.centerIn: parent
            spacing: 16 * root.u
            visible: !ios.connected || !panel.hasFrame
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                color: "white"; font.pixelSize: 20 * root.u
                text: ios.connected ? qsTr("Waiting for the first frame…")
                    : ios.starting ? qsTr("iOS is starting…") : qsTr("iOS is not running")
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                width: root.width * 0.8; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter
                color: "#8e8e93"; font.pixelSize: 14 * root.u
                text: ios.starting || ios.connected
                    ? qsTr("A boot takes about a minute; the first one after a new system several.")
                    : setup.tv ? qsTr("The screen will be the remote: swipe to move, tap to select, tap with two fingers for Back, hold for Home. Hold three fingers for the menu.")
                    : qsTr("Hold three fingers on the screen later for the menu.")
            }
            Btn { u: root.u; text: qsTr("Start iOS"); visible: !ios.connected && !ios.starting; onClicked: ios.start() }
            Btn { u: root.u; text: qsTr("Stop iOS"); visible: ios.connected || ios.starting; onClicked: ios.stop() }
            Btn { u: root.u; text: qsTr("Settings"); onClicked: settings.visible = true }
        }

        // Three fingers held: the system's controls over a dimmed panel.
        Rectangle {
            id: menu
            anchors.fill: parent
            visible: false
            color: "#c0000000"
            MouseArea { anchors.fill: parent; onClicked: menu.visible = false }
            Column {
                anchors.centerIn: parent
                spacing: 14 * root.u
                Btn { u: root.u; text: qsTr("Back to iOS"); onClicked: menu.visible = false }
                Btn { u: root.u; text: qsTr("Back"); visible: setup.tv; onClicked: { menu.visible = false; panel.pressBack() } }
                Btn { u: root.u; text: qsTr("Home"); visible: setup.tv; onClicked: { menu.visible = false; panel.pressHome() } }
                Btn { u: root.u; text: qsTr("Restart iOS"); onClicked: { menu.visible = false; ios.start() } }
                Btn { u: root.u; text: qsTr("Stop iOS"); onClicked: { menu.visible = false; ios.stop() } }
                Btn { u: root.u; text: qsTr("Settings"); onClicked: { menu.visible = false; settings.visible = true } }
                Btn { u: root.u; text: qsTr("Close the window (iOS keeps running)"); onClicked: Qt.quit() }
            }
        }
    }

    Settings {
        id: settings
        anchors.fill: parent
        visible: false
        u: root.u
        onPickIpa: {
            picker.active = true
            if (picker.item) picker.item.visible = true
        }
        onShowHistory: history.visible = true
    }

    IpaHistory {
        id: history
        anchors.fill: parent
        visible: false
        u: root.u
    }

    // Content Hub's picker, loaded when first wanted; it stays to see its transfer through.
    Loader {
        id: picker
        anchors.fill: parent
        active: false
        source: "qrc:/IpaPicker.qml"
        onLoaded: item.visible = true
        Connections {
            target: picker.item
            function onPicked() { settings.visible = false; history.visible = true }
        }
    }

    // The installer's refusals (no iOS here, say).
    Rectangle {
        id: toast
        property alias text: toastText.text
        visible: false
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom; anchors.bottomMargin: 48 * root.u
        width: Math.min(parent.width - 40 * root.u, toastText.implicitWidth + 32 * root.u)
        height: toastText.height + 24 * root.u; radius: 14 * root.u
        color: "#2c2c2e"
        Text {
            id: toastText
            anchors.centerIn: parent
            width: Math.min(implicitWidth, root.width - 72 * root.u)
            wrapMode: Text.WordWrap; color: "white"; font.pixelSize: 14 * root.u
        }
        Timer { id: toastTimer; interval: 4000; onTriggered: toast.visible = false }
    }
    Connections {
        target: ipa
        function onMessage(text) { toast.text = text; toast.visible = true; toastTimer.restart() }
    }

    // A new system: boot it.
    Connections {
        target: install
        function onFinished() { setup.refresh(); ios.start() }
    }
}
