// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// The first-run guide, as iDroid's SetupActivity: what this phone has, which device iOS is,
// the firmware from Apple, fwprep, then the system boots.
import QtQuick 2.12

Rectangle {
    id: guide
    property real u: 1
    color: "black"

    // check, device, download, install
    property string page: install.phase === "running" || install.phase === "failed" ? "install"
        : download.phase !== "idle" ? "download" : "check"
    readonly property var dev: setup.devices[setup.device]

    function gb(b) { return (b / 1e9).toFixed(b < 10e9 ? 1 : 0) + " GB" }
    function startFirmware() {
        if (setup.downloaded) { page = "install"; install.start(setup.device) }
        else { page = "download"; download.start(setup.device) }
    }

    Connections {
        target: download
        function onFinished() { setup.refresh(); guide.page = "install"; install.start(setup.device) }
    }

    component Heading: Text {
        width: parent.width
        color: "white"; font.pixelSize: 26 * guide.u; font.bold: true
        wrapMode: Text.WordWrap
    }
    component Body: Text {
        width: parent.width
        color: "#aeaeb2"; font.pixelSize: 15 * guide.u
        wrapMode: Text.WordWrap
        lineHeight: 1.15
    }
    // A requirement: ok (green), warn (yellow, works worse) or bad (red, cannot run).
    component Check: Row {
        property string label
        property string detail
        property string level: "ok"
        width: parent.width
        spacing: 12 * guide.u
        Rectangle {
            width: 12 * guide.u; height: width; radius: width / 2
            anchors.verticalCenter: parent.verticalCenter
            color: level === "ok" ? "#30d158" : level === "warn" ? "#ffd60a" : "#ff453a"
        }
        Column {
            width: parent.width - 24 * guide.u
            Text { text: label; color: "white"; font.pixelSize: 16 * guide.u }
            Text { text: detail; color: "#8e8e93"; font.pixelSize: 13 * guide.u; width: parent.width; wrapMode: Text.WordWrap }
        }
    }
    component Bar: Rectangle {
        property real value: 0
        width: parent.width; height: 8 * guide.u; radius: height / 2
        color: "#2c2c2e"
        Rectangle {
            width: parent.width * Math.max(0, Math.min(1, parent.value)); height: parent.height
            radius: parent.radius; color: "#0a84ff"
        }
    }

    Flickable {
        anchors.fill: parent
        anchors.margins: 24 * guide.u
        contentHeight: content.height
        clip: true

        Column {
            id: content
            width: parent.width
            spacing: 18 * guide.u

            // ---- what this phone has ----
            Column {
                width: parent.width
                spacing: 18 * guide.u
                visible: guide.page === "check"
                Item { width: 1; height: 24 * guide.u }
                Heading { text: "iTouch" }
                Body {
                    text: qsTr("Runs iOS on this phone with iDroid's ikernel: every iOS process is a Linux "
                        + "process here, no emulator and no Waydroid. The system is made from Apple's own "
                        + "firmware, downloaded from Apple's servers to this phone.")
                }
                Check {
                    label: qsTr("Processor")
                    level: setup.cpuMissing === "" ? "ok" : "bad"
                    detail: setup.cpuMissing === "" ? qsTr("64-bit ARM with LSE atomics")
                        : qsTr("Missing: %1").arg(setup.cpuMissing)
                }
                Check {
                    label: qsTr("Linux kernel")
                    level: !setup.kernelOk ? "bad" : setup.kernelUntested ? "warn" : "ok"
                    detail: setup.kernelRelease + (!setup.kernelOk
                        ? qsTr(": the processor has pointer authentication, which needs 5.13 or later")
                        : setup.kernelUntested ? qsTr(": older than iDroid is tested on; some apps may fail") : "")
                }
                Check {
                    label: qsTr("Memory")
                    level: setup.memoryBytes >= 7.0 * 1024 * 1024 * 1024 ? "ok" : "warn"
                    detail: guide.gb(setup.memoryBytes) + (setup.memoryBytes >= 7.0 * 1024 * 1024 * 1024 ? ""
                        : qsTr(": iOS will be slow and its apps closed often"))
                }
                Check {
                    label: qsTr("Graphics")
                    level: setup.gpuDevice ? "ok" : "warn"
                    detail: setup.gpuDevice ? qsTr("iOS draws on the GPU (%1)").arg(setup.gpuName)
                        : qsTr("No supported GPU: iOS draws on the processor, slowly")
                }
                Item { width: 1; height: 8 * guide.u }
                Btn {
                    u: guide.u; primary: true; text: qsTr("Continue")
                    enabled: setup.cpuMissing === "" && setup.kernelOk
                    onClicked: guide.page = "device"
                }
            }

            // ---- which device ----
            Column {
                width: parent.width
                spacing: 14 * guide.u
                visible: guide.page === "device"
                Item { width: 1; height: 24 * guide.u }
                Heading { text: qsTr("Choose the device") }
                Body { text: qsTr("iOS runs as one device, with that device's firmware. Each device keeps its own system; Settings switches between them.") }
                Repeater {
                    model: setup.devices
                    delegate: Rectangle {
                        width: content.width; height: 84 * guide.u; radius: 14 * guide.u
                        color: setup.device === index ? "#1c3a5e" : "#1c1c1e"
                        border.color: setup.device === index ? "#0a84ff" : "transparent"
                        border.width: 2 * guide.u
                        Column {
                            anchors.verticalCenter: parent.verticalCenter
                            x: 16 * guide.u; width: parent.width - 32 * guide.u
                            Text { text: modelData.name; color: "white"; font.pixelSize: 18 * guide.u }
                            Text {
                                color: "#8e8e93"; font.pixelSize: 13 * guide.u
                                text: modelData.system + " " + modelData.version + " (" + modelData.build + ") · "
                                    + qsTr("%1 download, %2 free needed").arg(guide.gb(modelData.download)).arg(guide.gb(modelData.needed))
                            }
                        }
                        MouseArea { anchors.fill: parent; onClicked: setup.device = index }
                    }
                }
                Check {
                    label: qsTr("Storage")
                    level: setup.storageOk ? "ok" : "bad"
                    detail: qsTr("%1 free, %2 needed").arg(guide.gb(setup.freeBytes)).arg(guide.gb(setup.neededBytes))
                }
                Item { width: 1; height: 8 * guide.u }
                Btn {
                    u: guide.u; primary: true; enabled: setup.storageOk
                    text: setup.downloaded ? qsTr("Install") : qsTr("Download from Apple")
                    onClicked: guide.startFirmware()
                }
                Btn { u: guide.u; text: qsTr("Back"); onClicked: guide.page = "check" }
            }

            // ---- the download ----
            Column {
                width: parent.width
                spacing: 14 * guide.u
                visible: guide.page === "download"
                Item { width: 1; height: 24 * guide.u }
                Heading { text: qsTr("Downloading %1 %2").arg(guide.dev.system).arg(guide.dev.version) }
                Body { text: qsTr("Only the parts iTouch needs, straight from Apple. It goes on where it stopped.") }
                Bar { value: download.total > 0 ? download.done / download.total : 0 }
                Body {
                    color: "white"
                    text: guide.gb(download.done) + " / " + guide.gb(download.total)
                        + (download.phase === "downloading" && download.speed > 0
                           ? " · " + (download.speed / 1e6).toFixed(1) + " MB/s · "
                             + qsTr("%1 min left").arg(Math.ceil((download.total - download.done) / download.speed / 60))
                           : "")
                }
                Body {
                    text: download.phase === "connecting" ? qsTr("Connecting to Apple…")
                        : download.phase === "waiting" ? qsTr("No connection (%1); trying again in %2 s").arg(download.error).arg(download.retryIn)
                        : download.phase === "verifying" ? qsTr("Checking what arrived…")
                        : download.phase === "paused" ? qsTr("Paused")
                        : download.phase === "failed" ? qsTr("Failed: %1").arg(download.error)
                        : download.phase === "done" ? qsTr("Downloaded") : ""
                }
                Btn {
                    u: guide.u
                    visible: download.phase !== "done"
                    text: download.phase === "paused" || download.phase === "failed" ? qsTr("Resume") : qsTr("Pause")
                    onClicked: download.phase === "paused" || download.phase === "failed"
                        ? download.start(setup.device) : download.stop()
                }
                Btn {
                    u: guide.u; danger: true
                    visible: download.phase === "paused" || download.phase === "failed"
                    text: qsTr("Delete the download")
                    onClicked: { setup.deleteFirmware(); guide.page = "device" }
                }
            }

            // ---- fwprep ----
            Column {
                width: parent.width
                spacing: 14 * guide.u
                visible: guide.page === "install"
                Item { width: 1; height: 24 * guide.u }
                Heading { text: qsTr("Making the system") }
                Body {
                    text: qsTr("Unpacking the firmware into iOS's file system: about ten minutes. Each image "
                        + "is deleted once unpacked, to save space.")
                }
                Bar { value: install.progress }
                Body {
                    color: "white"
                    text: install.phase === "failed" ? qsTr("Failed: %1").arg(install.error)
                        : ({system: qsTr("The System volume"), cryptex: qsTr("The OS cryptex"),
                            cache: qsTr("The shared cache"), registry: qsTr("The device's registry"),
                            data: qsTr("The Data volume"), done: qsTr("Done")})[install.step] || qsTr("Starting…")
                }
                Btn {
                    u: guide.u; visible: install.phase === "failed"
                    text: setup.downloaded ? qsTr("Try again") : qsTr("Download again")
                    onClicked: guide.startFirmware()
                }
            }
        }
    }
}
