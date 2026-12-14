// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// iDroid's InstallHistory: each IPA's job, from unpacking here to iOS's receipt.
import QtQuick 2.12

Rectangle {
    id: page
    property real u: 1
    color: "black"

    // While shown, the daemon's receipts as they come.
    Timer { interval: 1000; repeat: true; running: page.visible; triggeredOnStart: true; onTriggered: ipa.refresh() }

    function stageText(s) {
        return ({queued: qsTr("Queued"), unpacking: qsTr("Unpacking"), waiting: qsTr("Waiting for iOS"),
                 checking: qsTr("Checking the app"), moving: qsTr("Replacing the app bundle"),
                 registering: qsTr("Registering with iOS"), installed: qsTr("Registered in iOS"),
                 restoring: qsTr("Restoring the previous version"),
                 restored: qsTr("Update failed · Previous version restored"),
                 recovery: qsTr("Recovery pending · Restart iOS to retry"), invalid: qsTr("App validation failed"),
                 failed: qsTr("Installation failed"), unpack_failed: qsTr("Unpacking failed"),
                 interrupted: qsTr("Unpacking interrupted · Select the IPA again"),
                 unknown: qsTr("Installation result unavailable. Check the Home Screen.")})[s]
            || qsTr("Waiting for the installation result")
    }
    // The daemon's reasons in words of the history's own, as iDroid's InstallHistory.reason.
    function reason(s) {
        if (s.startsWith("Its executable is missing")) return qsTr("The app executable is missing or incomplete.")
        if (s.startsWith("Its Info.plist")) return qsTr("The app metadata in Info.plist is missing or invalid.")
        if (s.startsWith("The IPA file does not have one app")) return qsTr("Payload must contain exactly one app.")
        if (s.startsWith("LaunchServices did not")) return qsTr("LaunchServices failed to register the app.")
        if (s.startsWith("Installation was interrupted")) return qsTr("Installation was interrupted.")
        return s
    }
    function color(s) {
        return s === "installed" ? "#30d158"
            : ["failed", "invalid", "unpack_failed", "interrupted", "restored"].indexOf(s) >= 0 ? "#ff453a"
            : s === "unknown" || s === "recovery" ? "#ffd60a" : "#0a84ff"
    }

    Flickable {
        anchors.fill: parent
        anchors.margins: 20 * page.u
        contentHeight: content.height
        clip: true
        Column {
            id: content
            width: parent.width
            spacing: 12 * page.u
            Item { width: 1; height: 16 * page.u }
            Text { text: qsTr("IPA installation history"); color: "white"; font.pixelSize: 26 * page.u; font.bold: true; width: parent.width; wrapMode: Text.WordWrap }
            Text {
                width: parent.width; wrapMode: Text.WordWrap; color: "#8e8e93"; font.pixelSize: 13 * page.u
                text: qsTr("Registration does not verify the first launch. You can close this page while installation continues; "
                    + "an IPA waits for iOS's next start if it is not running.")
            }
            Text {
                visible: ipa.jobs.length === 0
                color: "white"; font.pixelSize: 15 * page.u
                text: qsTr("No installations on this device yet.")
            }
            Repeater {
                model: ipa.jobs
                delegate: Rectangle {
                    width: content.width; height: col.height + 24 * page.u
                    radius: 14 * page.u; color: "#1c1c1e"
                    Column {
                        id: col
                        x: 16 * page.u; anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 32 * page.u
                        spacing: 3 * page.u
                        Text { text: modelData.name; color: "white"; font.pixelSize: 16 * page.u; width: parent.width; elide: Text.ElideMiddle }
                        Text { text: page.stageText(modelData.stage); color: page.color(modelData.stage); font.pixelSize: 14 * page.u; width: parent.width; wrapMode: Text.WordWrap }
                        Text {
                            visible: modelData.detail !== "" && modelData.stage !== "installed"
                            text: page.reason(modelData.detail); color: "#aeaeb2"; font.pixelSize: 13 * page.u
                            width: parent.width; wrapMode: Text.WordWrap
                        }
                        Text {
                            color: "#8e8e93"; font.pixelSize: 12 * page.u
                            text: Qt.formatDateTime(modelData.time, "yyyy-MM-dd hh:mm")
                                + (modelData.bytes > 0 ? "   ·   " + qsTr("%1 unpacked").arg((modelData.bytes / 1e6).toFixed(1) + " MB") : "")
                        }
                    }
                }
            }
            Btn { u: page.u; primary: true; text: qsTr("Done"); onClicked: page.visible = false }
            Item { width: 1; height: 16 * page.u }
        }
    }
}
