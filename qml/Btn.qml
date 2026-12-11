// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
import QtQuick 2.12

Rectangle {
    id: btn
    property real u: 1
    property alias text: label.text
    property bool primary: false
    property bool danger: false
    signal clicked
    width: 300 * u
    height: 48 * u; radius: height / 2
    anchors.horizontalCenter: parent ? parent.horizontalCenter : undefined
    opacity: enabled ? 1 : 0.4
    color: primary ? (area.pressed ? "#0062cc" : "#0a84ff") : (area.pressed ? "#3a3a3c" : "#2c2c2e")
    Text {
        id: label
        anchors.centerIn: parent
        width: parent.width - 24 * btn.u
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        color: btn.danger ? "#ff453a" : "white"
        font.pixelSize: 16 * btn.u
    }
    MouseArea { id: area; anchors.fill: parent; onClicked: btn.clicked() }
}
