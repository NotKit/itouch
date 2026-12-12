// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// iDroid's SettingsActivity, what of it applies here: how iOS draws, stopping it, and the
// firmware and system on the phone.
import QtQuick 2.12

Rectangle {
    id: page
    property real u: 1
    color: "black"
    property bool confirmDelete: false

    component Toggle: Item {
        id: t
        property string label
        property string detail
        property bool checked
        signal toggled(bool on)
        width: parent.width; height: col.height + 12 * page.u
        opacity: enabled ? 1 : 0.4
        Column {
            id: col
            width: parent.width - knob.width - 16 * page.u
            anchors.verticalCenter: parent.verticalCenter
            Text { text: t.label; color: "white"; font.pixelSize: 17 * page.u }
            Text { text: t.detail; color: "#8e8e93"; font.pixelSize: 13 * page.u; width: parent.width; wrapMode: Text.WordWrap }
        }
        Rectangle {
            id: knob
            anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
            width: 52 * page.u; height: 32 * page.u; radius: height / 2
            color: t.checked ? "#30d158" : "#3a3a3c"
            Rectangle {
                width: parent.height - 4 * page.u; height: width; radius: width / 2; color: "white"
                y: 2 * page.u; x: t.checked ? parent.width - width - 2 * page.u : 2 * page.u
                Behavior on x { NumberAnimation { duration: 120 } }
            }
        }
        MouseArea { anchors.fill: parent; onClicked: t.toggled(!t.checked) }
    }

    Flickable {
        anchors.fill: parent
        anchors.margins: 24 * page.u
        contentHeight: content.height
        clip: true
        Column {
            id: content
            width: parent.width
            spacing: 18 * page.u
            Item { width: 1; height: 16 * page.u }
            Text { text: qsTr("Settings"); color: "white"; font.pixelSize: 26 * page.u; font.bold: true }

            Toggle {
                label: qsTr("Draw on the GPU")
                detail: setup.gpuDevice ? qsTr("%1. Off: on the processor, slowly. From the next start.").arg(setup.gpuName)
                    : qsTr("This phone has no supported GPU.")
                enabled: setup.gpuDevice
                checked: setup.gpu && setup.gpuDevice
                onToggled: setup.gpu = on
            }
            Toggle {
                label: qsTr("Zero-copy display")
                detail: qsTr("iOS's frames go straight into this window's buffers. Off: copied through the panel link. From the next start.")
                enabled: setup.gpu && setup.gpuDevice
                checked: setup.zeroCopy
                onToggled: setup.zeroCopy = on
            }

            Btn { u: page.u; text: qsTr("Restart iOS"); visible: setup.hasSystem; onClicked: { ios.start(); page.visible = false } }
            Btn { u: page.u; text: qsTr("Stop iOS"); visible: ios.connected || ios.starting; onClicked: ios.stop() }
            Btn {
                u: page.u; danger: true; visible: setup.downloaded
                text: qsTr("Delete the downloaded firmware")
                onClicked: setup.deleteFirmware()
            }
            Btn {
                u: page.u; danger: true; visible: setup.hasSystem
                text: page.confirmDelete ? qsTr("Delete iOS and all its data?") : qsTr("Delete the iOS system")
                onClicked: {
                    if (!page.confirmDelete) return page.confirmDelete = true
                    ios.stop()
                    setup.deleteSystem()
                    page.confirmDelete = false
                    page.visible = false
                }
            }

            Text {
                width: parent.width; wrapMode: Text.WordWrap
                color: "#8e8e93"; font.pixelSize: 13 * page.u
                text: qsTr("iTouch %1 · data in %2 (logs: ikernel.log, gpu-host.log, fwprep.log)")
                    .arg(setup.version).arg(setup.dataDir)
            }
            Btn { u: page.u; primary: true; text: qsTr("Done"); onClicked: { page.confirmDelete = false; page.visible = false } }
        }
    }
}
