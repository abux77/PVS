import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import PvsTest 1.0

ApplicationWindow {
    id: win
    width: 1060
    height: 760
    minimumWidth: 880
    minimumHeight: 660
    visible: true
    title: qsTr("PVS Hardware Test")
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property bool logExpanded: false

    readonly property color panelColor: "#16171c"
    readonly property color tileColor: "#1e2027"
    readonly property color borderColor: "#2a2d37"
    readonly property color mutedText: "#9aa0ae"
    readonly property color passColor: "#22c55e"
    readonly property color passBg: "#12291c"
    readonly property color failColor: "#ef4444"
    readonly property color failBg: "#2c1416"
    readonly property color warnColor: "#f59e0b"
    readonly property color warnBg: "#2c2210"
    readonly property int smallRadius: Math.min(4, theme.radius)

    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut; onActivated: { if (win.helpVisible) win.helpVisible = false } }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: { if (!backend.flashing) Qt.quit() } }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; onActivated: backend.runAutoChecks() }
    Shortcut { sequence: "F"; context: Qt.ApplicationShortcut; onActivated: { if (backend.canFlash) backend.flashFirmware() } }
    Shortcut { sequence: "U"; context: Qt.ApplicationShortcut; onActivated: { if (!backend.flashing && !backend.firmwareFetching) backend.fetchLatestFirmware() } }
    Shortcut { sequence: "O"; context: Qt.ApplicationShortcut; onActivated: { if (!backend.flashing) backend.chooseFirmwareFile() } }
    Shortcut { sequence: "M"; context: Qt.ApplicationShortcut; onActivated: backend.runMidiCcTest() }
    Shortcut { sequence: "N"; context: Qt.ApplicationShortcut; onActivated: backend.sendMidiNote() }
    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; onActivated: backend.resetTests() }
    Shortcut { sequence: "C"; context: Qt.ApplicationShortcut; onActivated: backend.reconnect() }
    Shortcut { sequence: "L"; context: Qt.ApplicationShortcut; onActivated: win.logExpanded = !win.logExpanded }

    // Crisp button matching Omarchy dark surfaces and live rounding.
    component ActionButton: Button {
        property bool primary: false
        implicitHeight: 34
        leftPadding: 14
        rightPadding: 14
        topPadding: 0
        bottomPadding: 0
        font.pixelSize: 13
        font.weight: primary ? Font.DemiBold : Font.Medium
        contentItem: Label {
            text: parent.text
            font: parent.font
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: !parent.enabled ? "#5f6573"
                 : parent.primary ? theme.accentForeground
                 : "#e8ecf4"
        }
        background: Rectangle {
            radius: theme.radius
            color: !parent.enabled ? "#1a1c22"
                 : parent.primary ? (parent.down ? Qt.darker(theme.accent, 1.15) : theme.accent)
                 : (parent.down ? "#2c303c" : parent.hovered ? "#252934" : win.tileColor)
            border.width: 1
            border.color: !parent.enabled ? "#242730"
                        : parent.primary ? theme.accent
                        : (parent.hovered ? "#424858" : win.borderColor)
        }
    }

    // Reusable status badge component for each hardware card.
    component StatusPill: Rectangle {
        property string label: ""
        property string kind: "neutral" // "pass", "fail", "warn", "accent", "neutral"
        implicitHeight: 24
        implicitWidth: pillText.implicitWidth + 18
        radius: win.smallRadius
        color: kind === "pass" ? win.passBg
             : kind === "fail" ? win.failBg
             : kind === "warn" ? win.warnBg
             : kind === "accent" ? theme.accent
             : "#242731"
        border.width: 1
        border.color: kind === "pass" ? win.passColor
                    : kind === "fail" ? win.failColor
                    : kind === "warn" ? win.warnColor
                    : kind === "accent" ? theme.accent
                    : win.borderColor

        Label {
            id: pillText
            anchors.centerIn: parent
            text: parent.label
            font.pixelSize: 12
            font.weight: Font.DemiBold
            color: parent.kind === "pass" ? win.passColor
                 : parent.kind === "fail" ? win.failColor
                 : parent.kind === "warn" ? win.warnColor
                 : parent.kind === "accent" ? theme.accentForeground
                 : "#d8dce6"
        }
    }

    // Reusable potentiometer sweep gauge row.
    component PotRow: ColumnLayout {
        property string titleText: ""
        property string paramName: ""
        property string valueText: ""
        property bool active: false
        property double normalized: 0
        property bool hasSweep: false
        property double minNorm: 1
        property double maxNorm: 0
        property int sweepPercent: 0
        property bool passed: false

        spacing: 6
        Layout.fillWidth: true

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Label {
                text: titleText
                font.pixelSize: 13
                font.weight: Font.DemiBold
                color: "#f2f4f8"
            }

            Label {
                text: paramName + (valueText.length > 0 ? " · " + valueText : "")
                font.pixelSize: 13
                color: win.mutedText
                Layout.fillWidth: true
                elide: Text.ElideRight
            }

            StatusPill {
                kind: passed ? "pass" : (active ? "accent" : "neutral")
                label: {
                    void translator.language
                    if (passed)
                        return qsTr("PASS (%1%)").arg(sweepPercent.toLocaleString(Qt.locale(), 'f', 0))
                    if (active)
                        return qsTr("Sweep %1%").arg(sweepPercent.toLocaleString(Qt.locale(), 'f', 0))
                    return qsTr("Waiting")
                }
            }
        }

        Rectangle {
            id: track
            Layout.fillWidth: true
            Layout.preferredHeight: 16
            radius: win.smallRadius
            color: "#0b0c0f"
            border.width: 1
            border.color: passed ? win.passColor : (active ? theme.accent : win.borderColor)
            clip: true

            // Covered physical sweep range [minNorm .. maxNorm].
            Rectangle {
                visible: hasSweep && maxNorm >= minNorm
                x: Math.round(minNorm * track.width)
                width: Math.max(4, Math.round((maxNorm - minNorm) * track.width))
                y: 1
                height: track.height - 2
                color: passed ? win.passColor : theme.accent
                opacity: passed ? 0.42 : 0.35
            }

            // Live wiper marker.
            Rectangle {
                visible: backend.connected
                x: Math.max(1, Math.min(track.width - width - 1, Math.round(normalized * (track.width - width))))
                y: 1
                width: 5
                height: track.height - 2
                radius: Math.min(2, win.smallRadius)
                color: passed ? win.passColor : (active ? theme.accent : "#7b8294")
            }
        }
    }

    // Mirror layout automatically for right-to-left Omarchy languages.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 12

            // Top bar: title, device health, mode, overall result, and actions.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: headerRow.implicitHeight + 20
                radius: theme.radius
                color: win.panelColor
                border.width: 1
                border.color: backend.allPassed ? win.passColor : win.borderColor

                RowLayout {
                    id: headerRow
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 12

                    Rectangle {
                        width: 10
                        height: 10
                        radius: 5
                        color: backend.connected ? win.passColor
                             : backend.bootselDetected ? win.warnColor
                             : win.failColor
                    }

                    ColumnLayout {
                        spacing: 2
                        Layout.fillWidth: true

                        RowLayout {
                            spacing: 10
                            Label {
                                text: qsTr("PVS Hardware Test")
                                font.pixelSize: 17
                                font.weight: Font.Bold
                                color: "#f5f7fb"
                            }
                            StatusPill {
                                visible: backend.connected || backend.bootselDetected
                                kind: (!backend.connected && backend.bootselDetected) || backend.pvsMode === 5 || backend.pvsMode === 6 ? "warn"
                                    : (backend.pvsMode > 0 ? "accent" : "neutral")
                                label: backend.connected
                                     ? qsTr("Mode: %1").arg(backend.pvsModeName)
                                     : qsTr("BOOTSEL: %1").arg(backend.bootselBoard.length > 0 ? backend.bootselBoard : "RPI-RP2")
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.pixelSize: 12
                            color: backend.connected ? win.mutedText
                                 : backend.bootselDetected ? win.warnColor
                                 : win.failColor
                            text: {
                                if (!backend.connected) {
                                    if (backend.connectionError.length > 0)
                                        return backend.connectionError
                                    if (backend.bootselDetected)
                                        return qsTr("BOOTSEL drive ready (%1) — press F to flash firmware").arg(backend.bootselBoard.length > 0 ? backend.bootselBoard : "RPI-RP2")
                                    return qsTr("Searching for PVS…")
                                }
                                var parts = [backend.serialDevice]
                                if (backend.firmwareInfo.length > 0) parts.push(backend.firmwareInfo)
                                if (backend.boardInfo.length > 0) parts.push(backend.boardInfo)
                                return parts.join(" · ")
                            }
                        }
                    }

                    StatusPill {
                        kind: backend.allPassed ? "pass" : "neutral"
                        label: {
                            void translator.language
                            if (backend.allPassed)
                                return qsTr("ALL PASS (4/4)")
                            return qsTr("%1 / 4 checks passed").arg(backend.checksPassedCount.toLocaleString(Qt.locale(), 'f', 0))
                        }
                    }

                    ActionButton {
                        text: qsTr("Run Checks")
                        primary: true
                        onClicked: backend.runAutoChecks()
                    }

                    ActionButton {
                        text: qsTr("Reset")
                        onClicked: backend.resetTests()
                    }

                    ActionButton {
                        text: "?"
                        leftPadding: 10
                        rightPadding: 10
                        implicitWidth: 34
                        onClicked: win.helpVisible = !win.helpVisible
                    }
                }
            }

            // Explicit banner when PVS is in USB Edit mode.
            Rectangle {
                visible: backend.connected && backend.pvsMode === 5
                Layout.fillWidth: true
                implicitHeight: 34
                radius: theme.radius
                color: win.warnBg
                border.width: 1
                border.color: win.warnColor

                Label {
                    anchors.centerIn: parent
                    text: qsTr("PVS is in USB Edit mode (A+D). Eject the PVS disk to resume hardware testing.")
                    color: win.warnColor
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                }
            }

            // Main two-column workspace.
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 12

                // Left card: 4x4 Pushbutton Matrix.
                Rectangle {
                    Layout.preferredWidth: 400
                    Layout.minimumWidth: 340
                    Layout.fillHeight: true
                    radius: theme.radius
                    color: win.panelColor
                    border.width: 1
                    border.color: backend.keysPassed ? win.passColor : win.borderColor

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 10

                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                text: qsTr("Pushbuttons")
                                font.pixelSize: 15
                                font.weight: Font.Bold
                                color: "#f5f7fb"
                                Layout.fillWidth: true
                            }
                            StatusPill {
                                kind: backend.keysPassed ? "pass" : "neutral"
                                label: {
                                    void translator.language
                                    return backend.keysPassed
                                        ? qsTr("PASS (16/16)")
                                        : qsTr("%1 / 16").arg(backend.keysTestedCount.toLocaleString(Qt.locale(), 'f', 0))
                                }
                            }
                        }

                        Label {
                            text: qsTr("Press every key on the 4×4 keypad. Mode keys (A–D, *, #) register on release.")
                            font.pixelSize: 12
                            color: win.mutedText
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }

                        GridLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            columns: 4
                            rows: 4
                            columnSpacing: 8
                            rowSpacing: 8

                            Repeater {
                                model: backend.keysModel

                                delegate: Rectangle {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    radius: theme.radius
                                    color: modelData.flash ? theme.accent
                                         : modelData.tested ? win.passBg
                                         : (modelData.isModeKey ? "#222430" : win.tileColor)
                                    border.width: modelData.flash || modelData.tested ? 2 : 1
                                    border.color: modelData.flash ? theme.accent
                                                : modelData.tested ? win.passColor
                                                : win.borderColor

                                    Behavior on color { ColorAnimation { duration: 120 } }

                                    ColumnLayout {
                                        anchors.centerIn: parent
                                        spacing: 2

                                        Label {
                                            Layout.alignment: Qt.AlignHCenter
                                            text: modelData.label
                                            font.pixelSize: 22
                                            font.weight: Font.Bold
                                            color: modelData.flash ? theme.accentForeground
                                                 : modelData.tested ? "#ecfdf5"
                                                 : "#eef1f6"
                                        }

                                        Label {
                                            visible: modelData.sublabel.length > 0
                                            Layout.alignment: Qt.AlignHCenter
                                            text: modelData.sublabel
                                            font.pixelSize: 10
                                            color: modelData.flash ? theme.accentForeground : win.mutedText
                                        }
                                    }

                                    Label {
                                        visible: modelData.tested
                                        anchors.top: parent.top
                                        anchors.right: parent.right
                                        anchors.margins: 6
                                        text: "✓"
                                        font.pixelSize: 12
                                        font.weight: Font.Bold
                                        color: modelData.flash ? theme.accentForeground : win.passColor
                                    }

                                    Label {
                                        visible: modelData.pressCount > 1
                                        anchors.bottom: parent.bottom
                                        anchors.right: parent.right
                                        anchors.margins: 5
                                        text: "×" + modelData.pressCount
                                        font.pixelSize: 10
                                        color: modelData.flash ? theme.accentForeground : win.mutedText
                                    }
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.pixelSize: 12
                            color: backend.lastKeyEvent.length > 0 ? "#d7dce8" : win.mutedText
                            text: backend.lastKeyEvent.length > 0
                                ? qsTr("Last: %1").arg(backend.lastKeyEvent)
                                : qsTr("Waiting for button press…")
                        }
                    }
                }

                // Right column: Potentiometers, OLED Display, and USB MIDI cards.
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 12

                    // Card 1: Both Potentiometers.
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: potsCol.implicitHeight + 24
                        radius: theme.radius
                        color: win.panelColor
                        border.width: 1
                        border.color: backend.potsPassed ? win.passColor : win.borderColor

                        ColumnLayout {
                            id: potsCol
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 10

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: qsTr("Potentiometers")
                                    font.pixelSize: 15
                                    font.weight: Font.Bold
                                    color: "#f5f7fb"
                                    Layout.fillWidth: true
                                }
                                StatusPill {
                                    kind: backend.potsPassed ? "pass" : "neutral"
                                    label: {
                                        void translator.language
                                        return backend.potsPassed
                                            ? qsTr("PASS (2/2)")
                                            : qsTr("%1 / 2").arg(backend.potsPassedCount.toLocaleString(Qt.locale(), 'f', 0))
                                    }
                                }
                            }

                            Label {
                                text: qsTr("Turn both knobs across at least 70% of their travel (GP26 / GP27).")
                                font.pixelSize: 12
                                color: win.mutedText
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            Label {
                                visible: backend.connected && !backend.rawPotsSupported &&
                                         (backend.pvsMode === 4 || backend.pvsMode === 7 || backend.pvsMode === 8)
                                text: {
                                    void translator.language
                                    return qsTr("Current firmware does not report pots in %1 — press A (Voice) to test pots.")
                                        .arg(backend.pvsModeName)
                                }
                                font.pixelSize: 12
                                color: win.warnColor
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            PotRow {
                                titleText: qsTr("Pot 1 (GP26)")
                                paramName: backend.pot1Param
                                valueText: backend.pot1ValueText
                                active: backend.pot1Active
                                normalized: backend.pot1Normalized
                                hasSweep: backend.pot1HasSweep
                                minNorm: backend.pot1Min
                                maxNorm: backend.pot1Max
                                sweepPercent: backend.pot1SweepPercent
                                passed: backend.pot1Passed
                            }

                            PotRow {
                                titleText: qsTr("Pot 2 (GP27)")
                                paramName: backend.pot2Param
                                valueText: backend.pot2ValueText
                                active: backend.pot2Active
                                normalized: backend.pot2Normalized
                                hasSweep: backend.pot2HasSweep
                                minNorm: backend.pot2Min
                                maxNorm: backend.pot2Max
                                sweepPercent: backend.pot2SweepPercent
                                passed: backend.pot2Passed
                            }
                        }
                    }

                    // Card 2: OLED Display presence + live 128x64 mirror.
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: oledCol.implicitHeight + 24
                        radius: theme.radius
                        color: win.panelColor
                        border.width: 1
                        border.color: backend.oledState === "pass" ? win.passColor
                                    : backend.oledState === "fail" ? win.failColor
                                    : win.borderColor

                        ColumnLayout {
                            id: oledCol
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 10

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: qsTr("OLED Display")
                                    font.pixelSize: 15
                                    font.weight: Font.Bold
                                    color: "#f5f7fb"
                                    Layout.fillWidth: true
                                }
                                StatusPill {
                                    kind: backend.oledState === "pass" ? "pass"
                                        : backend.oledState === "fail" ? "fail"
                                        : "neutral"
                                    label: backend.oledState === "pass" ? qsTr("PASS · Present")
                                         : backend.oledState === "fail" ? qsTr("FAIL · Offline")
                                         : qsTr("Checking…")
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 14

                                Rectangle {
                                    Layout.preferredWidth: 212
                                    Layout.preferredHeight: 108
                                    radius: win.smallRadius
                                    color: "#050608"
                                    border.width: 1
                                    border.color: backend.oledOnline ? theme.accent : win.borderColor

                                    OledView {
                                        anchors.fill: parent
                                        anchors.margins: 4
                                        source: backend
                                        pixelColor: "#e8f4ff"
                                    }

                                    Label {
                                        visible: backend.oledFrames === 0
                                        anchors.centerIn: parent
                                        text: backend.oledState === "fail" ? qsTr("No OLED detected") : qsTr("Waiting for frame…")
                                        font.pixelSize: 11
                                        color: win.mutedText
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 5

                                    Label {
                                        font.pixelSize: 13
                                        font.weight: Font.DemiBold
                                        color: backend.oledOnline ? win.passColor
                                             : backend.oledState === "fail" ? win.failColor : "#d8dce6"
                                        text: backend.oledOnline
                                            ? qsTr("SSD1306 online at %1").arg(backend.oledAddress.length > 0 ? backend.oledAddress : "0x3c")
                                            : (backend.oledState === "fail" ? qsTr("SSD1306 not detected on I2C") : qsTr("Probing I2C (GP15/GP14)…"))
                                    }

                                    Label {
                                        font.pixelSize: 12
                                        color: win.mutedText
                                        text: {
                                            void translator.language
                                            return qsTr("I2C errors: %1").arg(backend.oledErrors.toLocaleString(Qt.locale(), 'f', 0))
                                        }
                                    }

                                    Label {
                                        visible: backend.oledDiagnostic.length > 0
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                        font.pixelSize: 12
                                        color: win.mutedText
                                        text: backend.oledDiagnostic
                                    }

                                    Label {
                                        font.pixelSize: 12
                                        color: win.mutedText
                                        text: {
                                            void translator.language
                                            return qsTr("%n live frames received", "", backend.oledFrames)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Card 3: USB MIDI verification.
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        implicitHeight: midiCol.implicitHeight + 24
                        radius: theme.radius
                        color: win.panelColor
                        border.width: 1
                        border.color: backend.midiState === "pass" ? win.passColor
                                    : backend.midiState === "fail" ? win.failColor
                                    : win.borderColor

                        ColumnLayout {
                            id: midiCol
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 8

                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: qsTr("USB MIDI")
                                    font.pixelSize: 15
                                    font.weight: Font.Bold
                                    color: "#f5f7fb"
                                    Layout.fillWidth: true
                                }
                                StatusPill {
                                    kind: backend.midiState === "pass" ? "pass"
                                        : backend.midiState === "fail" ? "fail"
                                        : backend.midiState === "testing" ? "accent"
                                        : "neutral"
                                    label: backend.midiState === "pass" ? qsTr("PASS")
                                         : backend.midiState === "fail" ? qsTr("FAIL")
                                         : backend.midiState === "testing" ? qsTr("Testing…")
                                         : qsTr("Idle")
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                color: backend.midiDetected ? "#d8dce6" : win.failColor
                                text: backend.midiDetected
                                    ? qsTr("ALSA port %1 · %2").arg(backend.midiDevice, backend.midiDeviceName)
                                    : qsTr("PVS USB MIDI port not detected")
                            }

                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                font.pixelSize: 12
                                color: backend.midiState === "pass" ? win.passColor
                                     : backend.midiState === "fail" ? win.failColor
                                     : win.mutedText
                                text: backend.midiDetail.length > 0
                                    ? backend.midiDetail
                                    : qsTr("Sends a Channel 1 MIDI CC packet and verifies the PVS applies it.")
                            }

                            Label {
                                visible: backend.midiNoteDetail.length > 0
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                color: theme.accent
                                text: backend.midiNoteDetail
                            }

                            Item { Layout.fillHeight: true }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                ActionButton {
                                    text: qsTr("Test MIDI CC")
                                    enabled: backend.connected && backend.midiState !== "testing"
                                    onClicked: backend.runMidiCcTest()
                                }

                                ActionButton {
                                    text: qsTr("Send MIDI Note")
                                    enabled: backend.midiDetected
                                    onClicked: backend.sendMidiNote()
                                }

                                Item { Layout.fillWidth: true }
                            }
                        }
                    }
                }
            }

            // Firmware flashing strip (works on running PVS or blank BOOTSEL Pico).
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: flashCol.implicitHeight + 20
                radius: theme.radius
                color: win.panelColor
                border.width: 1
                border.color: backend.flashState === "pass" ? win.passColor
                            : backend.flashState === "fail" ? win.failColor
                            : backend.flashing ? theme.accent
                            : (!backend.connected && backend.bootselDetected) ? win.warnColor
                            : win.borderColor

                ColumnLayout {
                    id: flashCol
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Label {
                                    text: qsTr("Firmware Flash")
                                    font.pixelSize: 14
                                    font.weight: Font.Bold
                                    color: "#f5f7fb"
                                }

                                Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideMiddle
                                    font.pixelSize: 12
                                    color: backend.firmwareFileValid ? "#cfd5e2" : win.warnColor
                                    text: backend.firmwareFileName.length > 0
                                        ? (backend.firmwareFileName + " · " + backend.firmwareFileSummary)
                                        : backend.firmwareFileSummary
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                color: backend.firmwareFetching ? theme.accent
                                     : backend.flashState === "pass" ? win.passColor
                                     : backend.flashState === "fail" ? win.failColor
                                     : backend.flashing ? theme.accent
                                     : backend.bootselDetected ? win.warnColor
                                     : win.mutedText
                                text: {
                                    if (backend.firmwareFetching && backend.firmwareFetchStatus.length > 0)
                                        return backend.firmwareFetchStatus
                                    if (backend.flashStatus.length > 0)
                                        return backend.flashStatus
                                    if (backend.bootselDetected)
                                        return qsTr("BOOTSEL drive detected (%1) — ready to flash directly").arg(backend.bootselPath)
                                    if (backend.connected)
                                        return qsTr("Reboots connected PVS into BOOTSEL, copies UF2, and verifies the new build.")
                                    return qsTr("Connect a PVS over USB or hold BOOTSEL while plugging in a new Pico.")
                                }
                            }
                        }

                        StatusPill {
                            kind: backend.firmwareFetching ? "accent"
                                : backend.flashState === "pass" ? "pass"
                                : backend.flashState === "fail" ? "fail"
                                : backend.flashing ? "accent"
                                : backend.bootselDetected ? "warn"
                                : "neutral"
                            label: {
                                void translator.language
                                if (backend.firmwareFetching)
                                    return qsTr("Fetching…")
                                if (backend.flashing)
                                    return qsTr("Flashing %1%").arg(Math.round(backend.flashProgress * 100).toLocaleString(Qt.locale(), 'f', 0))
                                if (backend.flashState === "pass")
                                    return qsTr("Flashed")
                                if (backend.flashState === "fail")
                                    return qsTr("Failed")
                                if (backend.bootselDetected)
                                    return qsTr("BOOTSEL")
                                return backend.canFlash ? qsTr("Ready") : qsTr("Waiting")
                            }
                        }

                        ActionButton {
                            text: backend.firmwareFetching ? qsTr("Fetching…") : qsTr("Fetch Latest")
                            enabled: !backend.flashing && !backend.firmwareFetching
                            onClicked: backend.fetchLatestFirmware()
                        }

                        ActionButton {
                            text: qsTr("Choose UF2…")
                            enabled: !backend.flashing
                            onClicked: backend.chooseFirmwareFile()
                        }

                        ActionButton {
                            text: backend.flashing ? qsTr("Flashing…") : qsTr("Flash Unit")
                            primary: !backend.connected && backend.bootselDetected && backend.canFlash
                            enabled: backend.canFlash
                            onClicked: backend.flashFirmware()
                        }
                    }

                    Rectangle {
                        visible: backend.flashing || backend.flashState === "pass"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 4
                        radius: Math.min(2, win.smallRadius)
                        color: "#0b0c0f"
                        clip: true

                        Rectangle {
                            width: Math.max(4, Math.round(parent.width * backend.flashProgress))
                            height: parent.height
                            radius: parent.radius
                            color: backend.flashState === "pass" ? win.passColor : theme.accent
                            Behavior on width { NumberAnimation { duration: 100 } }
                        }
                    }
                }
            }

            // Collapsible serial diagnostic log strip.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: win.logExpanded ? 124 : 32
                radius: theme.radius
                color: win.panelColor
                border.width: 1
                border.color: win.borderColor
                clip: true

                Behavior on Layout.preferredHeight { NumberAnimation { duration: 120 } }

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Label {
                            text: qsTr("Serial Log")
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            color: win.mutedText
                        }

                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.family: "monospace"
                            font.pixelSize: 11
                            color: "#cfd5e2"
                            text: backend.logLines.length > 0 ? backend.logLines[backend.logLines.length - 1] : qsTr("No messages yet")
                        }

                        ActionButton {
                            implicitHeight: 20
                            leftPadding: 10
                            rightPadding: 10
                            text: win.logExpanded ? qsTr("Hide") : qsTr("Show")
                            font.pixelSize: 11
                            onClicked: win.logExpanded = !win.logExpanded
                        }
                    }

                    ListView {
                        visible: win.logExpanded
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        model: backend.logLines
                        onCountChanged: positionViewAtEnd()
                        delegate: Item {
                            width: ListView.view.width
                            height: 16
                            Label {
                                anchors.fill: parent
                                text: modelData
                                font.family: "monospace"
                                font.pixelSize: 11
                                color: "#c2c9d8"
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }

        // Keyboard shortcuts overlay toggled with "?".
        Rectangle {
            visible: win.helpVisible
            anchors.fill: parent
            color: "#cc090a0d"
            z: 20

            MouseArea {
                anchors.fill: parent
                onClicked: win.helpVisible = false
            }

            Rectangle {
                anchors.centerIn: parent
                width: Math.min(440, win.width - 48)
                height: helpCol.implicitHeight + 36
                radius: theme.radius
                color: win.panelColor
                border.width: 1
                border.color: theme.accent

                ColumnLayout {
                    id: helpCol
                    anchors.fill: parent
                    anchors.margins: 18
                    spacing: 10

                    Label {
                        text: qsTr("Keyboard Shortcuts")
                        font.pixelSize: 16
                        font.weight: Font.Bold
                        color: "#f5f7fb"
                    }

                    Repeater {
                        model: [
                            { key: "Space", desc: qsTr("Run automated OLED and USB MIDI checks") },
                            { key: "F", desc: qsTr("Flash selected UF2 firmware to connected PVS or BOOTSEL Pico") },
                            { key: "U", desc: qsTr("Fetch latest firmware release from GitHub") },
                            { key: "O", desc: qsTr("Choose a firmware .uf2 file") },
                            { key: "M", desc: qsTr("Run USB MIDI CC round-trip test") },
                            { key: "N", desc: qsTr("Send USB MIDI Note 36 (triggers Phrase 1)") },
                            { key: "R", desc: qsTr("Reset all hardware test results") },
                            { key: "C", desc: qsTr("Reconnect USB serial and MIDI ports") },
                            { key: "L", desc: qsTr("Toggle serial log drawer") },
                            { key: "?", desc: qsTr("Show or hide this help overlay") },
                            { key: "Q", desc: qsTr("Quit") }
                        ]

                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 12

                            Rectangle {
                                Layout.preferredWidth: 68
                                implicitHeight: 24
                                radius: win.smallRadius
                                color: win.tileColor
                                border.width: 1
                                border.color: win.borderColor
                                Label {
                                    anchors.centerIn: parent
                                    text: modelData.key
                                    font.family: "monospace"
                                    font.pixelSize: 12
                                    font.weight: Font.Bold
                                    color: theme.accent
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                text: modelData.desc
                                font.pixelSize: 13
                                color: "#dfe3ec"
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                }
            }
        }
    }
}
