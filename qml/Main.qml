// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
import QtQuick 2.12
import Ikpanel 1.0

Rectangle {
    id: root
    color: "black"
    width: 390; height: 844

    Panel {
        id: panel
        anchors.fill: parent
        focus: true
        visible: ios.connected
        onMenuRequested: menu.visible = true
    }

    // iOS turned its panel off (no lock screen, so this is only the idle dim): a tap wakes it.
    MouseArea {
        anchors.fill: parent
        visible: ios.connected && !ios.panelOn
        onClicked: panel.pressSide()
    }

    component Btn: Rectangle {
        property alias text: label.text
        signal clicked
        width: Math.min(root.width * 0.7, 520); height: 64; radius: 32
        color: area.pressed ? "#3a3a3c" : "#2c2c2e"
        anchors.horizontalCenter: parent.horizontalCenter
        Text { id: label; anchors.centerIn: parent; color: "white"; font.pixelSize: 22 }
        MouseArea { id: area; anchors.fill: parent; onClicked: parent.clicked() }
    }

    // Nothing to show yet: iOS is not running, or it is booting.
    Column {
        anchors.centerIn: parent
        spacing: 24
        visible: !ios.connected || !panel.hasFrame
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            color: "white"; font.pixelSize: 26
            text: ios.connected ? "Waiting for the first frame…"
                : ios.starting ? "iOS is starting…" : "iOS is not running"
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            width: root.width * 0.8; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter
            color: "#8e8e93"; font.pixelSize: 18
            text: ios.starting || ios.connected
                ? "A boot takes about a minute; the first one after a new firmware several."
                : "Starts ikernel with the root in ~/idroid. Hold three fingers on the screen later for this menu."
        }
        Btn { text: "Start iOS"; visible: !ios.connected && !ios.starting; onClicked: ios.start() }
        Btn { text: "Stop iOS"; visible: ios.connected || ios.starting; onClicked: ios.stop() }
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
            spacing: 20
            Btn { text: "Back to iOS"; onClicked: menu.visible = false }
            Btn { text: "Restart iOS"; onClicked: { menu.visible = false; ios.start() } }
            Btn { text: "Stop iOS"; onClicked: { menu.visible = false; ios.stop() } }
            Btn { text: "Close the window (iOS keeps running)"; onClicked: Qt.quit() }
        }
    }
}
