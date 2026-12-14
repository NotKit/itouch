// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// iDroid's SettingsActivity, what of it applies here: the device the app is (each keeps its own
// system), apps into iOS, how it draws, and the firmware and system on the phone.
import QtQuick 2.12

Rectangle {
    id: page
    property real u: 1
    color: "black"
    property int expanded: -1         // the device row showing its actions
    property bool confirmDeleteOther: false
    readonly property var dev: setup.devices[setup.device]
    readonly property bool busy: install.phase === "running" || download.phase === "connecting"
        || download.phase === "downloading" || download.phase === "verifying"

    signal pickIpa()
    signal showHistory()

    onVisibleChanged: { expanded = -1; confirmDeleteOther = false; setup.refresh() }

    function switchTo(i) {
        // boot.sh stops the running system before it boots the next one.
        setup.device = i
        page.visible = false
        if (setup.installed(i)) ios.start()
        else ios.stop()  // the guide gets the new device's firmware
    }

    component Section: Text {
        color: "#8e8e93"; font.pixelSize: 13 * page.u
        topPadding: 8 * page.u
    }
    component Card: Rectangle {
        default property alias rows: col.data
        width: parent.width; height: col.height
        radius: 14 * page.u; color: "#1c1c1e"; clip: true
        Column { id: col; width: parent.width }
    }
    // A row with a chevron, as in iDroid's settings.
    component Row2: Item {
        id: r
        property string label
        property string detail
        property bool chevron: true
        signal clicked
        width: parent.width; height: rc.height + 24 * page.u
        opacity: enabled ? 1 : 0.4
        Rectangle { anchors.fill: parent; color: ra.pressed ? "#2c2c2e" : "transparent" }
        Column {
            id: rc
            x: 16 * page.u; anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 48 * page.u
            Text { text: r.label; color: "white"; font.pixelSize: 17 * page.u; width: parent.width; elide: Text.ElideRight }
            Text {
                text: r.detail; visible: text !== ""
                color: "#8e8e93"; font.pixelSize: 13 * page.u; width: parent.width; wrapMode: Text.WordWrap
            }
        }
        Text {
            visible: r.chevron
            anchors.right: parent.right; anchors.rightMargin: 16 * page.u; anchors.verticalCenter: parent.verticalCenter
            text: "›"; color: "#636366"; font.pixelSize: 24 * page.u
        }
        MouseArea { id: ra; anchors.fill: parent; onClicked: r.clicked() }
    }
    component Toggle: Item {
        id: t
        property string label
        property string detail
        property bool checked
        signal toggled(bool on)
        width: parent.width; height: col.height + 24 * page.u
        opacity: enabled ? 1 : 0.4
        Column {
            id: col
            x: 16 * page.u
            width: parent.width - knob.width - 48 * page.u
            anchors.verticalCenter: parent.verticalCenter
            Text { text: t.label; color: "white"; font.pixelSize: 17 * page.u }
            Text { text: t.detail; color: "#8e8e93"; font.pixelSize: 13 * page.u; width: parent.width; wrapMode: Text.WordWrap }
        }
        Rectangle {
            id: knob
            anchors.right: parent.right; anchors.rightMargin: 16 * page.u; anchors.verticalCenter: parent.verticalCenter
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
        anchors.margins: 20 * page.u
        contentHeight: content.height
        clip: true
        Column {
            id: content
            width: parent.width
            spacing: 10 * page.u
            Item { width: 1; height: 16 * page.u }
            Text { text: qsTr("Settings"); color: "white"; font.pixelSize: 30 * page.u; font.bold: true }

            Section { text: qsTr("DEVICE") }
            Card {
                Repeater {
                    model: setup.devices
                    delegate: Column {
                        width: parent.width
                        readonly property bool current: index === setup.device
                        Row2 {
                            label: modelData.name
                            detail: modelData.system + " " + modelData.version
                                + (current && (ios.connected || ios.starting) ? qsTr(" · running now")
                                   : current ? qsTr(" · this device")
                                   : modelData.installed ? qsTr(" · installed") : "")
                            onClicked: {
                                page.confirmDeleteOther = false
                                page.expanded = page.expanded === index ? -1 : index
                            }
                        }
                        // This device: restart, power off or delete it. Another: switching powers
                        // the running one off; what is on it stays.
                        Column {
                            visible: page.expanded === index
                            width: parent.width
                            spacing: 10 * page.u
                            bottomPadding: 14 * page.u
                            Text {
                                x: 16 * page.u; width: parent.width - 32 * page.u; wrapMode: Text.WordWrap
                                color: "#aeaeb2"; font.pixelSize: 14 * page.u
                                visible: text !== ""
                                text: current ? (modelData.installed ? "" : qsTr("No system yet: the guide downloads its firmware."))
                                    : page.busy ? qsTr("A firmware is being downloaded or installed. Pause it or let it finish first.")
                                    : qsTr("%1 is powered off; what is on it stays.").arg(page.dev.name)
                                      + (modelData.installed ? "" : " " + qsTr("%1 has no system yet: its firmware is downloaded first (%2 free needed).")
                                         .arg(modelData.name).arg((modelData.needed / 1e9).toFixed(0) + " GB"))
                            }
                            Btn {
                                u: page.u; primary: true; visible: !current; enabled: !page.busy
                                text: qsTr("Switch to %1").arg(modelData.name)
                                onClicked: page.switchTo(index)
                            }
                            Btn {
                                u: page.u; visible: current && modelData.installed
                                text: ios.connected || ios.starting ? qsTr("Restart %1").arg(modelData.system) : qsTr("Start %1").arg(modelData.system)
                                onClicked: { ios.start(); page.visible = false }
                            }
                            Btn {
                                u: page.u; visible: current && (ios.connected || ios.starting)
                                text: qsTr("Power off %1").arg(modelData.system)
                                onClicked: ios.stop()
                            }
                            Btn {
                                u: page.u; danger: true; visible: modelData.installed
                                text: page.confirmDeleteOther ? qsTr("Delete it and all its data?") : qsTr("Delete its system")
                                onClicked: {
                                    if (!page.confirmDeleteOther) return page.confirmDeleteOther = true
                                    if (current) ios.stop()
                                    setup.deleteSystemOf(index)
                                    page.confirmDeleteOther = false
                                    page.expanded = -1
                                    if (current) page.visible = false  // the guide, for a new one
                                }
                            }
                        }
                        Rectangle { visible: index < setup.devices.length - 1; x: 16 * page.u; width: parent.width - x; height: 1; color: "#2c2c2e" }
                    }
                }
            }

            Section { text: qsTr("APPS"); visible: setup.ios && setup.hasSystem }
            Card {
                visible: setup.ios && setup.hasSystem
                Row2 {
                    label: qsTr("Install IPA")
                    detail: qsTr("Choose a local .ipa or .tipa file to install in %1").arg(page.dev.system)
                    onClicked: page.pickIpa()
                }
                Rectangle { x: 16 * page.u; width: parent.width - x; height: 1; color: "#2c2c2e" }
                Row2 {
                    label: qsTr("IPA installation history")
                    detail: qsTr("Progress, registration and rollback results")
                    onClicked: page.showHistory()
                }
            }

            Section { text: qsTr("DISPLAY") }
            Card {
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
                    detail: qsTr("The system's frames go straight into this window's buffers. Off: copied through the panel link. From the next start.")
                    enabled: setup.gpu && setup.gpuDevice
                    checked: setup.zeroCopy
                    onToggled: setup.zeroCopy = on
                }
            }

            Item { width: 1; height: 8 * page.u }
            Btn {
                u: page.u; danger: true; visible: setup.downloaded
                text: qsTr("Delete the downloaded firmware")
                onClicked: setup.deleteFirmware()
            }

            Text {
                width: parent.width; wrapMode: Text.WordWrap
                color: "#8e8e93"; font.pixelSize: 13 * page.u
                text: qsTr("iTouch %1 · data in %2 (logs: ikernel.log, gpu-host.log, fwprep.log)")
                    .arg(setup.version).arg(setup.dataDir)
            }
            Btn { u: page.u; primary: true; text: qsTr("Done"); onClicked: page.visible = false }
            Item { width: 1; height: 16 * page.u }
        }
    }
}
