import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtMultimedia

ApplicationWindow {
    id: win
    width: 960
    height: 640
    minimumWidth: 520
    minimumHeight: 380
    visible: true
    title: "Snapcam"
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property string notice: ""

    function clock(seconds) {
        const pad = n => String(n).padStart(2, "0")
        return pad(Math.floor(seconds / 60)) + ":" + pad(seconds % 60)
    }

    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = false }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; onActivated: backend.snapshot() }
    Shortcut { sequences: [StandardKey.Copy]; context: Qt.ApplicationShortcut; onActivated: backend.copy() }
    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; onActivated: backend.toggleRecording() }
    Shortcut { sequence: "C"; context: Qt.ApplicationShortcut; onActivated: backend.nextCamera() }
    Shortcut { sequence: "T"; context: Qt.ApplicationShortcut; enabled: !backend.live; onActivated: backend.retry() }
    Shortcut { sequence: "O"; context: Qt.ApplicationShortcut; onActivated: backend.openFolder() }

    Connections {
        target: backend
        function onSnapped() { flash.restart() }
        function onCopied() {
            win.notice = qsTr("Copied to the clipboard")
            noticeTimer.restart()
        }
        function onSaved(path) {
            win.notice = qsTr("Saved %1").arg(path.replace(/^\/home\/[^\/]+/, "~"))
            noticeTimer.restart()
        }
    }
    Timer { id: noticeTimer; interval: 4000; onTriggered: win.notice = "" }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        VideoOutput {
            id: view
            anchors { left: parent.left; right: parent.right; top: parent.top; bottom: bar.top }
            Component.onCompleted: backend.videoSink = view.videoSink
            Binding { target: backend; property: "previewWidth"; value: Math.round(view.width * Screen.devicePixelRatio) }
        }

        // A blink of white says the picture was taken.
        Rectangle {
            anchors.fill: view
            color: "white"
            opacity: 0
            NumberAnimation on opacity { id: flash; running: false; from: 0.7; to: 0; duration: 250 }
        }

        Column {
            anchors.centerIn: view
            width: Math.min(view.width - 48, 520)
            visible: backend.error !== ""
            spacing: 16
            Label {
                width: parent.width
                text: backend.error
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 18
                color: "#ff8a80"
                background: Rectangle { color: "#cc0e0e10"; radius: theme.radius; anchors.fill: parent; anchors.margins: -12 }
            }
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: !backend.live && backend.cameras.length > 0
                text: qsTr("Try again")
                Material.roundedScale: theme.radius
                onClicked: backend.retry()
            }
        }

        Rectangle {
            anchors { top: view.top; left: view.left; margins: 16 }
            visible: backend.recording
            color: "#cc0e0e10"
            radius: Math.min(4, theme.radius)
            width: recordingRow.width + 20
            height: recordingRow.height + 12
            Row {
                id: recordingRow
                anchors.centerIn: parent
                spacing: 8
                Rectangle {
                    width: 12; height: 12; radius: 6; color: "#ff3b30"
                    anchors.verticalCenter: parent.verticalCenter
                    SequentialAnimation on opacity {
                        running: backend.recording; loops: Animation.Infinite
                        NumberAnimation { to: 0.2; duration: 600 }
                        NumberAnimation { to: 1; duration: 600 }
                    }
                }
                Label { text: win.clock(backend.elapsed); font.pixelSize: 16; font.family: "monospace" }
            }
        }

        Label {
            anchors { bottom: view.bottom; horizontalCenter: view.horizontalCenter; bottomMargin: 16 }
            visible: win.notice !== ""
            text: win.notice
            elide: Text.ElideMiddle
            width: Math.min(implicitWidth, view.width - 48)
            padding: 8
            background: Rectangle { color: "#cc0e0e10"; radius: Math.min(4, theme.radius) }
        }

        Rectangle {
            id: bar
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: 72
            color: "#17171a"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 12

                ComboBox {
                    Layout.preferredWidth: 260
                    Material.roundedScale: theme.radius
                    model: backend.cameras
                    currentIndex: backend.cameraIndex
                    enabled: backend.cameras.length > 1
                    onActivated: index => backend.cameraIndex = index
                }

                Item { Layout.fillWidth: true }

                Button {
                    id: snapshotButton
                    text: qsTr("Snapshot")
                    highlighted: true
                    Material.roundedScale: theme.radius
                    // A highlighted button keeps white text, which a light
                    // accent swallows; use the color that reads on it.
                    contentItem: Label {
                        text: snapshotButton.text
                        font: snapshotButton.font
                        color: theme.accentForeground
                        opacity: snapshotButton.enabled ? 1 : 0.4
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    enabled: backend.live
                    onClicked: backend.snapshot()
                }
                Button {
                    text: qsTr("Copy")
                    Material.roundedScale: theme.radius
                    enabled: backend.live
                    onClicked: backend.copy()
                }
                Button {
                    text: backend.recording ? qsTr("Stop") : qsTr("Record")
                    Material.roundedScale: theme.radius
                    Material.background: backend.recording ? "#ff3b30" : undefined
                    enabled: backend.live && !backend.finishing
                    onClicked: backend.toggleRecording()
                }

                Item { Layout.fillWidth: true }

                Button {
                    text: qsTr("Open folder")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: backend.openFolder()
                }
                // Keeps the two main buttons centered against the camera picker.
                Item { Layout.preferredWidth: 140 }
            }
        }

        Rectangle {
            anchors.fill: parent
            visible: win.helpVisible
            color: "#e60e0e10"
            MouseArea { anchors.fill: parent; onClicked: win.helpVisible = false }
            GridLayout {
                anchors.centerIn: parent
                columns: 2
                columnSpacing: 32
                rowSpacing: 12
                Repeater {
                    model: [
                        "Space", qsTr("Take a snapshot"),
                        "Ctrl+C", qsTr("Copy the picture to the clipboard"),
                        "R", qsTr("Start or stop recording"),
                        "C", qsTr("Next camera"),
                        "O", qsTr("Open the folder"),
                        "T", qsTr("Try the camera again"),
                        "?", qsTr("Show or hide this help"),
                        "Q", qsTr("Quit")
                    ]
                    delegate: Label {
                        required property string modelData
                        text: modelData
                        font.pixelSize: 16
                    }
                }
            }
        }
    }
}
