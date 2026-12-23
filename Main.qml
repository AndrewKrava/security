import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 960
    height: 760
    minimumWidth: 420
    minimumHeight: 360
    visible: true
    title: qsTr("TPM Key Sign / Verify Demo")
    color: theme.bg

    QtObject {
        id: theme
        readonly property color bg: "#0d1117"
        readonly property color panel: "#161b22"
        readonly property color panel2: "#1c2330"
        readonly property color border: "#30363d"
        readonly property color text: "#e6edf3"
        readonly property color subtext: "#8b949e"
        readonly property color ok: "#2ea043"
        readonly property color fail: "#f85149"
        readonly property color warn: "#d29922"
        readonly property color busy: "#3b82f6"
    }

    function stateColor(s) {
        switch (s) {
        case "ok": return theme.ok
        case "fail": return theme.fail
        case "busy": return theme.busy
        default: return theme.border
        }
    }
    function levelColor(l) {
        switch (l) {
        case "ok": return theme.ok
        case "fail": return theme.fail
        case "warn": return theme.warn
        default: return theme.subtext
        }
    }
    function licenseText(s) {
        switch (s) {
        case "valid": return qsTr("LICENCED ON THIS MACHINE")
        case "invalid": return qsTr("NOT LICENCED — key does not match")
        case "not_enrolled": return qsTr("NOT REGISTERED")
        case "error": return qsTr("ERROR")
        default: return qsTr("UNKNOWN — run a check")
        }
    }
    function licenseColor(s) {
        if (s === "valid") return theme.ok
        if (s === "invalid" || s === "error") return theme.fail
        return theme.subtext
    }

    // ---------------- reusable pieces ----------------

    component StepCard: Rectangle {
        id: card
        property string title: ""
        property string subtitle: ""
        property string state: "idle"
        Layout.fillWidth: true
        implicitHeight: 86
        radius: 10
        color: theme.panel
        border.width: 1
        border.color: Qt.alpha(win.stateColor(card.state), card.state === "idle" ? 0.5 : 1.0)
        RowLayout {
            anchors.fill: parent
            anchors.margins: 14
            spacing: 12
            Item {
                implicitWidth: 18; implicitHeight: 18
                Rectangle { anchors.centerIn: parent; width: 16; height: 16; radius: 8; color: win.stateColor(card.state) }
                Rectangle {
                    anchors.centerIn: parent; visible: card.state === "busy"
                    width: 16; height: 16; radius: 8; color: "transparent"
                    border.width: 2; border.color: theme.busy
                    SequentialAnimation on scale {
                        running: card.state === "busy"; loops: Animation.Infinite
                        NumberAnimation { from: 0.6; to: 1.5; duration: 700 }
                        NumberAnimation { from: 1.5; to: 0.6; duration: 700 }
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true; spacing: 2
                Text { text: card.title; color: theme.text; font.pixelSize: 15; font.bold: true }
                Text { text: card.subtitle; color: theme.subtext; font.pixelSize: 12; Layout.fillWidth: true; elide: Text.ElideRight }
            }
        }
    }

    component DemoButton: Rectangle {
        id: btn
        property string label: ""
        property bool primary: false
        property bool enabledState: true
        signal clicked()
        readonly property color baseColor: primary ? theme.busy : theme.panel2
        implicitWidth: txt.implicitWidth + 28
        implicitHeight: 38
        radius: 8
        opacity: enabledState ? 1.0 : 0.4
        color: ma.pressed ? Qt.darker(baseColor, 1.25) : (ma.containsMouse ? Qt.lighter(baseColor, 1.15) : baseColor)
        border.width: 1
        border.color: primary ? theme.busy : theme.border
        Text { id: txt; anchors.centerIn: parent; text: btn.label; color: theme.text; font.pixelSize: 13; font.bold: btn.primary }
        MouseArea { id: ma; anchors.fill: parent; hoverEnabled: true; enabled: btn.enabledState; cursorShape: Qt.PointingHandCursor; onClicked: btn.clicked() }
    }

    component OutputPanel: Rectangle {
        id: op
        property string heading: ""
        property string body: ""
        property string placeholder: ""
        Layout.fillWidth: true
        implicitHeight: 130
        radius: 10
        color: theme.panel
        border.width: 1
        border.color: theme.border
        ColumnLayout {
            anchors.fill: parent; anchors.margins: 12; spacing: 6
            Text { text: op.heading; color: theme.subtext; font.pixelSize: 12; font.bold: true }
            ScrollView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                TextArea {
                    readOnly: true; wrapMode: TextArea.WrapAnywhere; selectByMouse: true
                    color: op.body.length ? theme.text : theme.subtext
                    font.family: "monospace"; font.pixelSize: 12; background: null
                    text: op.body.length ? op.body : op.placeholder
                }
            }
        }
    }

    component ThemedTab: TabButton {
        id: tb
        contentItem: Text {
            text: tb.text; color: tb.checked ? theme.text : theme.subtext
            font.pixelSize: 14; font.bold: tb.checked
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            color: tb.checked ? theme.panel2 : "transparent"
            radius: 8
            border.width: 1
            border.color: tb.checked ? theme.border : "transparent"
        }
    }

    // ---------------- log model + sink ----------------

    ListModel { id: logModel }
    function appendLog(level, text) {
        logModel.append({ "t": Qt.formatTime(new Date(), "hh:mm:ss"), "lvl": level, "msg": text })
        logView.positionViewAtEnd()
    }
    Connections {
        target: crypto
        function onLogMessage(level, text) { win.appendLog(level, text) }
    }
    // Like a real app: show which backend, then check the licence on this machine.
    Component.onCompleted: { crypto.emitStartupLog(); crypto.checkLicense() }

    // ---------------- layout ----------------

    // Everything sits inside a ScrollView so the window can be smaller than the
    // content (e.g. on a Steam Deck screen) and still scroll.
    ScrollView {
        id: scroll
        anchors.fill: parent
        padding: 18
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

    ColumnLayout {
        width: scroll.availableWidth
        spacing: 14

        // header
        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                spacing: 2
                Text { text: qsTr("TPM Key · Sign · Verify"); color: theme.text; font.pixelSize: 22; font.bold: true }
                Text { text: qsTr("Device-bound signing. Needs a real TPM — no software fallback."); color: theme.subtext; font.pixelSize: 13 }
            }
            Item { Layout.fillWidth: true }
            Rectangle {
                radius: 14; color: theme.panel2; border.width: 1; border.color: theme.border
                implicitWidth: badge.implicitWidth + 24; implicitHeight: 30
                Text { id: badge; anchors.centerIn: parent; text: crypto.backendName; color: theme.subtext; font.pixelSize: 12 }
            }
        }

        // tabs
        TabBar {
            id: tabBar
            Layout.fillWidth: true
            background: Rectangle { color: "transparent" }
            ThemedTab { text: qsTr("App workflow (local)") }
            ThemedTab { text: qsTr("Manual steps") }
        }

        // Shown only when the TPM is not reachable. The app does nothing without it.
        Rectangle {
            Layout.fillWidth: true
            visible: !crypto.ready
            implicitHeight: noTpmCol.implicitHeight + 24
            radius: 10
            color: Qt.alpha(theme.fail, 0.12)
            border.width: 1
            border.color: theme.fail
            ColumnLayout {
                id: noTpmCol
                anchors.fill: parent; anchors.margins: 12; spacing: 4
                Text { text: qsTr("NO TPM ACCESS — app disabled"); color: theme.fail; font.pixelSize: 15; font.bold: true }
                Text {
                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                    color: theme.subtext; font.pixelSize: 13
                    text: crypto.readyError + "\n" + (Qt.platform.os === "windows"
                          ? qsTr("Check that the TPM is on in the firmware and the Windows TPM service is running, then start the app again.")
                          : qsTr("Run ./setup-tpm-access.sh, then log out and in, and start the app again."))
                }
            }
        }

        StackLayout {
            Layout.fillWidth: true
            enabled: crypto.ready
            opacity: crypto.ready ? 1.0 : 0.4
            currentIndex: tabBar.currentIndex

            // ---------- PAGE 0: app workflow ----------
            ColumnLayout {
                spacing: 14

                Rectangle {
                    Layout.fillWidth: true
                    radius: 10; color: theme.panel; border.width: 1; border.color: theme.border
                    implicitHeight: wfInfo.implicitHeight + 24
                    Text {
                        id: wfInfo
                        anchors.fill: parent; anchors.margins: 12
                        wrapMode: Text.WordWrap; color: theme.subtext; font.pixelSize: 13
                        text: qsTr("1) Registration — create the device key and save its PUBLIC key to the local \"server\" folder.\n") +
                              qsTr("2) Check licence — sign a random challenge with the device key, then verify it with the saved public key.\n") +
                              qsTr("Copy the app and the server folder to another PC: its key will not match, so the check fails. That is the copy protection.\n") +
                              qsTr("Note: in a real app the registration step also needs a registration key (a one-time credential) that proves you are allowed to register on the server.")
                    }
                }

                // big status banner
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 72
                    radius: 10
                    color: Qt.alpha(win.licenseColor(crypto.licenseState), 0.12)
                    border.width: 1
                    border.color: win.licenseColor(crypto.licenseState)
                    RowLayout {
                        anchors.fill: parent; anchors.margins: 16; spacing: 14
                        Rectangle { width: 18; height: 18; radius: 9; color: win.licenseColor(crypto.licenseState) }
                        Text {
                            text: win.licenseText(crypto.licenseState)
                            color: theme.text; font.pixelSize: 20; font.bold: true
                            Layout.fillWidth: true
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true; spacing: 10
                    StepCard {
                        title: qsTr("1 · Registration")
                        state: crypto.enrolled ? "ok" : "idle"
                        subtitle: crypto.enrolled ? qsTr("Public key stored on the server") : qsTr("This device is not registered yet")
                    }
                    Text { text: "→"; color: theme.subtext; font.pixelSize: 22 }
                    StepCard {
                        title: qsTr("2 · Launch check")
                        state: crypto.licenseState === "valid" ? "ok"
                               : (crypto.licenseState === "invalid" || crypto.licenseState === "error") ? "fail" : "idle"
                        subtitle: qsTr("Signs a challenge, verifies with stored key")
                    }
                }

                RowLayout {
                    Layout.fillWidth: true; spacing: 10
                    DemoButton { label: qsTr("Register this device"); primary: true; onClicked: crypto.enrollDevice() }
                    DemoButton { label: qsTr("Check licence"); onClicked: crypto.checkLicense() }
                    Item { Layout.fillWidth: true }
                    DemoButton { label: qsTr("Unregister"); enabledState: crypto.enrolled; onClicked: crypto.revokeEnrollment() }
                }

                Rectangle {
                    Layout.fillWidth: true
                    radius: 10; color: theme.panel; border.width: 1; border.color: theme.border
                    implicitHeight: storeCol.implicitHeight + 24
                    ColumnLayout {
                        id: storeCol
                        anchors.fill: parent; anchors.margins: 12; spacing: 4
                        Text { text: qsTr("SERVER STORE (local disk)"); color: theme.subtext; font.pixelSize: 12; font.bold: true }
                        Text { text: crypto.serverStorePath; color: theme.text; font.family: "monospace"; font.pixelSize: 12; Layout.fillWidth: true; wrapMode: Text.WrapAnywhere }
                        Text { text: qsTr("Backend: ") + crypto.backendName; color: theme.subtext; font.pixelSize: 12 }
                    }
                }

                Item { Layout.fillHeight: true }
            }

            // ---------- PAGE 1: manual steps ----------
            ColumnLayout {
                spacing: 14

                RowLayout {
                    Layout.fillWidth: true; spacing: 10
                    StepCard {
                        title: qsTr("1 · Key Pair"); state: crypto.keyState
                        subtitle: crypto.hasKey ? qsTr("Private kept inside · public exported") : qsTr("No key yet")
                    }
                    Text { text: "→"; color: theme.subtext; font.pixelSize: 22 }
                    StepCard {
                        title: qsTr("2 · Sign"); state: crypto.signState
                        subtitle: crypto.hasSignature ? qsTr("Signature created") : qsTr("Nothing signed yet")
                    }
                    Text { text: "→"; color: theme.subtext; font.pixelSize: 22 }
                    StepCard {
                        title: qsTr("3 · Verify"); state: crypto.verifyState
                        subtitle: crypto.verifyState === "ok" ? qsTr("Valid signature")
                                  : crypto.verifyState === "fail" ? qsTr("Invalid / tampered") : qsTr("Not verified yet")
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    radius: 10; color: theme.panel; border.width: 1; border.color: theme.border
                    implicitHeight: msgCol.implicitHeight + 24
                    ColumnLayout {
                        id: msgCol
                        anchors.fill: parent; anchors.margins: 12; spacing: 8
                        Text { text: qsTr("Message to sign"); color: theme.subtext; font.pixelSize: 12; font.bold: true }
                        TextField {
                            id: msgField
                            Layout.fillWidth: true
                            text: "license-data-123"
                            color: theme.text; font.family: "monospace"; font.pixelSize: 14; selectByMouse: true
                            background: Rectangle { radius: 6; color: theme.bg; border.width: 1; border.color: msgField.activeFocus ? theme.busy : theme.border }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 8
                            Text { text: qsTr("SHA-256:"); color: theme.subtext; font.pixelSize: 11 }
                            Text { Layout.fillWidth: true; text: crypto.sha256Hex(msgField.text); color: theme.subtext; font.family: "monospace"; font.pixelSize: 11; elide: Text.ElideRight }
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true; spacing: 10
                    DemoButton { label: qsTr("Create key pair"); primary: true; onClicked: crypto.createKey() }
                    DemoButton { label: qsTr("Sign"); enabledState: crypto.hasKey; onClicked: crypto.sign(msgField.text) }
                    DemoButton { label: qsTr("Verify"); enabledState: crypto.hasSignature; onClicked: crypto.verify(msgField.text) }
                    DemoButton { label: qsTr("Verify tampered"); enabledState: crypto.hasSignature; onClicked: crypto.verify(msgField.text + " [tampered]") }
                    Item { Layout.fillWidth: true }
                    DemoButton { label: qsTr("Clear"); onClicked: crypto.clearAll() }
                }

                RowLayout {
                    Layout.fillWidth: true; spacing: 12
                    OutputPanel { heading: qsTr("PUBLIC KEY (PEM) — safe to share"); body: crypto.publicKeyPem; placeholder: qsTr("Create a key pair to see the public key.") }
                    OutputPanel { heading: qsTr("SIGNATURE (hex)"); body: crypto.signatureHex; placeholder: qsTr("Sign a message to see the signature.") }
                }

                Item { Layout.fillHeight: true }
            }
        }

        // shared log
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 200
            radius: 10; color: theme.panel; border.width: 1; border.color: theme.border
            ColumnLayout {
                anchors.fill: parent; anchors.margins: 12; spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: qsTr("LOG"); color: theme.subtext; font.pixelSize: 12; font.bold: true }
                    Item { Layout.fillWidth: true }
                    DemoButton {
                        label: qsTr("Copy all")
                        onClicked: {
                            var s = ""
                            for (var i = 0; i < logModel.count; ++i) {
                                var e = logModel.get(i)
                                s += e.t + "  " + e.lvl.toUpperCase() + "  " + e.msg + "\n"
                            }
                            logClipboard.text = s
                            logClipboard.selectAll()
                            logClipboard.copy()
                            logClipboard.deselect()
                        }
                    }
                    DemoButton { label: qsTr("Clear log"); onClicked: logModel.clear() }
                }
                // Off-screen helper: lets "Copy all" put the whole log on the clipboard.
                TextEdit { id: logClipboard; visible: false; readOnly: true }
                ListView {
                    id: logView
                    Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                    model: logModel
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    delegate: RowLayout {
                        width: ListView.view ? ListView.view.width : 0
                        spacing: 10
                        TextEdit { text: model.t; color: theme.subtext; font.family: "monospace"; font.pixelSize: 12; readOnly: true; selectByMouse: true; textFormat: TextEdit.PlainText }
                        TextEdit { text: model.lvl.toUpperCase(); color: win.levelColor(model.lvl); font.family: "monospace"; font.pixelSize: 12; font.bold: true; Layout.preferredWidth: 42; readOnly: true; selectByMouse: true; textFormat: TextEdit.PlainText }
                        TextEdit { text: model.msg; color: theme.text; font.pixelSize: 13; wrapMode: TextEdit.WordWrap; Layout.fillWidth: true; readOnly: true; selectByMouse: true; textFormat: TextEdit.PlainText }
                    }
                }
            }
        }
    }
    }
}
