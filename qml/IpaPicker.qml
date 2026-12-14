// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// IPA files from another app through Content Hub (iDroid's InstallActivity picks with Android's
// document picker): the files arrive in HubIncoming/, and the installer takes them from there.
import QtQuick 2.12
import Lomiri.Content 1.3

Rectangle {
    id: picker
    color: "white"
    property var transfer: null
    signal picked()

    ContentPeerPicker {
        anchors.fill: parent
        visible: picker.visible
        showTitle: true
        contentType: ContentType.All
        handler: ContentHandler.Source
        onPeerSelected: {
            peer.selectionType = ContentTransfer.Multiple
            picker.transfer = peer.request()
            picker.visible = false
        }
        onCancelPressed: picker.visible = false
    }

    Connections {
        target: picker.transfer
        function onStateChanged() {
            const t = picker.transfer
            if (t.state !== ContentTransfer.Charged) return
            const urls = []
            for (let i = 0; i < t.items.length; i++) urls.push(t.items[i].url)
            // No finalize(): it would clean HubIncoming/ before the installer has read it; the
            // installer deletes each file once it is unpacked.
            ipa.install(urls)
            picker.transfer = null
            picker.picked()
        }
    }
}
