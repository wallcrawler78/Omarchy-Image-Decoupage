pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import qs.Commons as Commons
import qs.Ui as Ui

Ui.Panel {
    id: root

    moduleName: "io.github.wallcrawler78.omarchy-image-decoupage"
    manageIpc: false

    property var anchorItem: null
    property var hostWidget: null
    readonly property var barIdentity: hostWidget || root

    readonly property color bgColor: Commons.Color.popups && Commons.Color.popups.background
        ? Commons.Color.popups.background
        : (Commons.Color.background ? Commons.Color.background : "#1a1b26")
    readonly property color borderColor: Commons.Color.popups && Commons.Color.popups.border
        ? Commons.Color.popups.border
        : Qt.rgba(fgColor.r, fgColor.g, fgColor.b, 0.16)
    readonly property color fgColor: Commons.Color.popups && Commons.Color.popups.text
        ? Commons.Color.popups.text
        : (Commons.Color.foreground ? Commons.Color.foreground : "#c0caf5")
    readonly property color mutedColor: Commons.Color.muted ? Commons.Color.muted : "#787c99"
    readonly property color accentColor: Commons.Color.accent ? Commons.Color.accent : "#7aa2f7"
    readonly property color surfaceColor: Qt.lighter(bgColor, 1.18)
    readonly property color cardHoverColor: Qt.rgba(accentColor.r, accentColor.g, accentColor.b, 0.15)
    readonly property real cardRadius: Commons.Style.cornerRadius !== undefined
        ? Math.min(Math.max(Commons.Style.cornerRadius, 6), 12)
        : 8

    property var recentSessions: []

    function open() {
        recentFileView.reload();
        if (root.controller && typeof root.controller.show === "function") {
            root.controller.show();
        }
    }

    function close() {
        if (root.controller && typeof root.controller.hide === "function") {
            root.controller.hide();
        }
    }

    function toggle() {
        if (root.opened) {
            root.close();
        } else {
            root.open();
        }
    }

    function switchPanel(direction) {
        if (root.bar && typeof root.bar.switchPanelFrom === "function") {
            return root.bar.switchPanelFrom(root.barIdentity, direction);
        }
        return false;
    }

    function closePanel() {
        root.close();
    }

    function recentFilePath() {
        const xdgData = Quickshell.env("XDG_DATA_HOME");
        if (xdgData && xdgData.length > 0) {
            return xdgData + "/omarchy-decoupage/recent.json";
        }
        const home = Quickshell.env("HOME");
        return (home && home.length > 0 ? home : "/tmp") + "/.local/share/omarchy-decoupage/recent.json";
    }

    function launchCapture(args) {
        const cmdArgs = Array.isArray(args) ? args : [args];
        captureProc.command = [
            "/bin/sh",
            "-c",
            "cmd=$(command -v omarchy-decoupage-capture || printf '%s/.local/bin/omarchy-decoupage-capture' \"$HOME\"); exec \"$cmd\" \"$@\"",
            "omarchy-decoupage-capture"
        ].concat(cmdArgs);
        captureProc.startDetached();
        closePanel();
    }

    function parseRecentJson() {
        try {
            const raw = recentFileView.text();
            if (!raw || raw.trim().length === 0) {
                root.recentSessions = [];
                return;
            }
            const parsed = JSON.parse(raw);
            if (!Array.isArray(parsed)) {
                root.recentSessions = [];
                return;
            }
            const out = [];
            for (let i = 0; i < parsed.length && out.length < 5; ++i) {
                const item = parsed[i];
                if (!item || !item.sessionDir) {
                    continue;
                }
                const fallbackTitle = String(item.sessionDir).split("/").filter(Boolean).pop() || "Session";
                out.push({
                    sessionDir: String(item.sessionDir),
                    title: item.title && String(item.title).length > 0 ? String(item.title) : fallbackTitle,
                    thumbPath: item.thumbPath ? String(item.thumbPath) : "",
                    updatedAt: item.updatedAt ? String(item.updatedAt) : "",
                    chunkCount: typeof item.chunkCount === "number" ? item.chunkCount : 0,
                    revisionCount: typeof item.revisionCount === "number" ? item.revisionCount : 0
                });
            }
            root.recentSessions = out;
        } catch (e) {
            root.recentSessions = [];
        }
    }

    function formatRelativeTime(isoString) {
        if (!isoString || isoString.length === 0) {
            return "";
        }
        const parsedMs = Date.parse(isoString);
        if (isNaN(parsedMs)) {
            return "";
        }
        const diffSec = Math.max(0, Math.floor((Date.now() - parsedMs) / 1000));
        if (diffSec < 60) {
            return "just now";
        }
        const diffMin = Math.floor(diffSec / 60);
        if (diffMin < 60) {
            return diffMin + "m ago";
        }
        const diffHr = Math.floor(diffMin / 60);
        if (diffHr < 24) {
            return diffHr + "h ago";
        }
        const diffDays = Math.floor(diffHr / 24);
        if (diffDays < 7) {
            return diffDays + "d ago";
        }
        return isoString.slice(0, 10);
    }

    function svgIconUri(kind, strokeColor) {
        const hex = (strokeColor ? strokeColor.toString() : "#c0caf5").replace("#", "%23");
        const acc = (root.accentColor ? root.accentColor.toString() : "#7aa2f7").replace("#", "%23");
        let body = "";
        switch (kind) {
        case "decoupage":
            body = "<rect x='3.5' y='3.5' width='8' height='7' rx='1.5'/>"
                + "<rect x='12.5' y='13.5' width='8' height='7' rx='1.5' stroke='" + acc + "'/>"
                + "<path d='M14.5 4.5h5a1 1 0 0 1 1 1v4'/>"
                + "<path d='M9.5 19.5h-5a1 1 0 0 1-1-1v-4'/>"
                + "<path d='M3 12h18' stroke-dasharray='2.2 2.4'/>";
            break;
        case "region":
            body = "<path d='M4 8V5.5A1.5 1.5 0 0 1 5.5 4H8'/>"
                + "<path d='M16 4h2.5A1.5 1.5 0 0 1 20 5.5V8'/>"
                + "<path d='M20 16v2.5a1.5 1.5 0 0 1-1.5 1.5H16'/>"
                + "<path d='M8 20H5.5A1.5 1.5 0 0 1 4 18.5V16'/>"
                + "<path d='M12 8.5v7M8.5 12h7'/>";
            break;
        case "window":
            body = "<rect x='3.5' y='4.5' width='17' height='15' rx='2'/>"
                + "<path d='M3.5 9h17'/>"
                + "<circle cx='6.5' cy='6.75' r='0.75' fill='" + hex + "' stroke='none'/>"
                + "<circle cx='9.2' cy='6.75' r='0.75' fill='" + hex + "' stroke='none'/>";
            break;
        case "fullscreen":
            body = "<rect x='3.5' y='4.5' width='17' height='13' rx='1.5'/>"
                + "<path d='M8 20.5h8M12 17.5v3'/>"
                + "<path d='M7 10V8h2M17 10V8h-2M7 13v2h2M17 13v2h-2'/>";
            break;
        case "scroll":
            body = "<rect x='6' y='3.5' width='12' height='17' rx='2'/>"
                + "<path d='M9.5 8.5h5M9.5 12h5'/>"
                + "<path d='M12 14.5v3.5M10 16.2l2 2 2-2'/>";
            break;
        case "clipboard":
            body = "<rect x='5.5' y='5' width='13' height='15.5' rx='2'/>"
                + "<rect x='9' y='3' width='6' height='3.5' rx='1'/>"
                + "<path d='M9 11.5h6M9 15h4'/>";
            break;
        case "open":
            body = "<path d='M3.5 7.5a2 2 0 0 1 2-2H10l2 2h6.5a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2z'/>";
            break;
        case "settings":
            body = "<circle cx='12' cy='12' r='3'/>"
                + "<path d='M12 3.5v2.2M12 18.3v2.2M4.7 7.8l1.9 1.1M17.4 15.1l1.9 1.1M4.7 16.2l1.9-1.1M17.4 8.9l1.9-1.1'/>";
            break;
        default:
            body = "<rect x='4' y='4' width='16' height='16' rx='2'/>";
            break;
        }
        return "data:image/svg+xml;utf8,"
            + "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' width='24' height='24' "
            + "fill='none' stroke='" + hex + "' stroke-width='1.75' stroke-linecap='round' stroke-linejoin='round'>"
            + body + "</svg>";
    }

    Process {
        id: captureProc
    }

    FileView {
        id: recentFileView
        path: root.recentFilePath()
        watchChanges: true
        preload: true
        printErrors: false
        onLoaded: root.parseRecentJson()
        onFileChanged: recentFileView.reload()
        onLoadFailed: root.recentSessions = []
    }

    Component.onCompleted: parseRecentJson()
    onOpenedChanged: {
        if (opened) {
            recentFileView.reload();
        }
    }

    Rectangle {
        implicitWidth: 360
        implicitHeight: Math.min(560, Math.max(260, contentCol.implicitHeight + 28))
        width: implicitWidth
        height: implicitHeight
        radius: root.cardRadius + 2
        color: root.bgColor
        border.width: 1
        border.color: root.borderColor

        Flickable {
            id: scrollView
            anchors.fill: parent
            anchors.margins: 14
            contentWidth: width
            contentHeight: contentCol.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: contentCol
                width: scrollView.width
                spacing: 10

                // Header
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Rectangle {
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        radius: 7
                        color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.16)
                        border.width: 1
                        border.color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.35)

                        Image {
                            anchors.centerIn: parent
                            width: 17
                            height: 17
                            sourceSize.width: 17
                            sourceSize.height: 17
                            source: root.svgIconUri("decoupage", root.fgColor)
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1

                        Text {
                            text: "Omarchy Image Decoupage"
                            color: root.fgColor
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        Text {
                            text: "Slice · Snap · Markup · AI Fill"
                            color: root.mutedColor
                            font.pixelSize: 10
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }

                    Rectangle {
                        id: settingsBtn
                        Layout.preferredHeight: 26
                        Layout.preferredWidth: settingsRow.implicitWidth + 14
                        radius: 6
                        color: settingsMouse.containsMouse
                            ? root.cardHoverColor
                            : Qt.rgba(root.fgColor.r, root.fgColor.g, root.fgColor.b, 0.06)
                        border.width: 1
                        border.color: settingsMouse.containsMouse
                            ? Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.45)
                            : Qt.rgba(root.fgColor.r, root.fgColor.g, root.fgColor.b, 0.12)

                        RowLayout {
                            id: settingsRow
                            anchors.centerIn: parent
                            spacing: 4

                            Image {
                                Layout.preferredWidth: 13
                                Layout.preferredHeight: 13
                                sourceSize.width: 13
                                sourceSize.height: 13
                                source: root.svgIconUri("settings", settingsMouse.containsMouse ? root.accentColor : root.fgColor)
                            }

                            Text {
                                text: "Settings"
                                color: settingsMouse.containsMouse ? root.accentColor : root.fgColor
                                font.pixelSize: 11
                                font.weight: Font.Medium
                            }
                        }

                        MouseArea {
                            id: settingsMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.launchCapture(["settings"])
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: Qt.rgba(root.fgColor.r, root.fgColor.g, root.fgColor.b, 0.10)
                }

                Text {
                    text: "CAPTURE & OPEN"
                    color: root.mutedColor
                    font.pixelSize: 10
                    font.weight: Font.Bold
                    font.letterSpacing: 0.7
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 6
                    rowSpacing: 6

                    Repeater {
                        model: [
                            { mode: "region",     label: "Region",           sub: "Slurp area",    icon: "region" },
                            { mode: "window",     label: "Window",           sub: "Pick window",   icon: "window" },
                            { mode: "fullscreen", label: "Fullscreen",       sub: "Active screen", icon: "fullscreen" },
                            { mode: "scroll",     label: "Scroll (Long Page)", sub: "Tall capture", icon: "scroll" },
                            { mode: "clipboard",  label: "From Clipboard",   sub: "Paste PNG",     icon: "clipboard" },
                            { mode: "open",       label: "Open Image...",    sub: "PNG / session", icon: "open" }
                        ]

                        delegate: Rectangle {
                            id: actionCard
                            required property var modelData
                            Layout.fillWidth: true
                            Layout.preferredHeight: 46
                            radius: root.cardRadius
                            color: actionMouse.containsMouse ? root.cardHoverColor : root.surfaceColor
                            border.width: 1
                            border.color: actionMouse.containsMouse
                                ? Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.55)
                                : Qt.rgba(root.fgColor.r, root.fgColor.g, root.fgColor.b, 0.10)

                            Behavior on color {
                                ColorAnimation { duration: 100 }
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 8
                                spacing: 8

                                Image {
                                    Layout.preferredWidth: 16
                                    Layout.preferredHeight: 16
                                    sourceSize.width: 16
                                    sourceSize.height: 16
                                    source: root.svgIconUri(
                                        actionCard.modelData.icon,
                                        actionMouse.containsMouse ? root.accentColor : root.fgColor
                                    )
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1

                                    Text {
                                        text: actionCard.modelData.label
                                        color: root.fgColor
                                        font.pixelSize: 12
                                        font.weight: Font.Medium
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }

                                    Text {
                                        text: actionCard.modelData.sub
                                        color: root.mutedColor
                                        font.pixelSize: 10
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                }
                            }

                            MouseArea {
                                id: actionMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.launchCapture([actionCard.modelData.mode])
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: Qt.rgba(root.fgColor.r, root.fgColor.g, root.fgColor.b, 0.10)
                }

                RowLayout {
                    Layout.fillWidth: true

                    Text {
                        text: "RECENT SESSIONS"
                        color: root.mutedColor
                        font.pixelSize: 10
                        font.weight: Font.Bold
                        font.letterSpacing: 0.7
                        Layout.fillWidth: true
                    }

                    Text {
                        visible: root.recentSessions.length > 0
                        text: root.recentSessions.length + " saved"
                        color: root.mutedColor
                        font.pixelSize: 10
                    }
                }

                Rectangle {
                    visible: root.recentSessions.length === 0
                    Layout.fillWidth: true
                    Layout.preferredHeight: 44
                    radius: root.cardRadius
                    color: Qt.rgba(root.fgColor.r, root.fgColor.g, root.fgColor.b, 0.03)
                    border.width: 1
                    border.color: Qt.rgba(root.fgColor.r, root.fgColor.g, root.fgColor.b, 0.08)

                    Text {
                        anchors.centerIn: parent
                        text: "No recent .decoupage sessions yet"
                        color: root.mutedColor
                        font.pixelSize: 11
                    }
                }

                Repeater {
                    model: root.recentSessions

                    delegate: Rectangle {
                        id: recentCard
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredHeight: 48
                        radius: root.cardRadius
                        color: recentMouse.containsMouse ? root.cardHoverColor : root.surfaceColor
                        border.width: 1
                        border.color: recentMouse.containsMouse
                            ? Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, 0.55)
                            : Qt.rgba(root.fgColor.r, root.fgColor.g, root.fgColor.b, 0.10)

                        Behavior on color {
                            ColorAnimation { duration: 100 }
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 6
                            spacing: 8

                            Rectangle {
                                Layout.preferredWidth: 36
                                Layout.preferredHeight: 36
                                radius: 5
                                clip: true
                                color: Qt.rgba(root.bgColor.r, root.bgColor.g, root.bgColor.b, 0.9)
                                border.width: 1
                                border.color: Qt.rgba(root.fgColor.r, root.fgColor.g, root.fgColor.b, 0.12)

                                Image {
                                    id: thumbImg
                                    anchors.fill: parent
                                    fillMode: Image.PreserveAspectCrop
                                    asynchronous: true
                                    source: recentCard.modelData.thumbPath.length > 0 ? ("file://" + recentCard.modelData.thumbPath) : ""
                                    visible: status === Image.Ready
                                }

                                Image {
                                    anchors.centerIn: parent
                                    width: 16
                                    height: 16
                                    sourceSize.width: 16
                                    sourceSize.height: 16
                                    visible: !thumbImg.visible
                                    source: root.svgIconUri("decoupage", root.mutedColor)
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Text {
                                    text: recentCard.modelData.title
                                    color: root.fgColor
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6

                                    Text {
                                        text: recentCard.modelData.chunkCount + " chunks · " + recentCard.modelData.revisionCount + " rev"
                                        color: root.mutedColor
                                        font.pixelSize: 10
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }

                                    Text {
                                        readonly property string rel: root.formatRelativeTime(recentCard.modelData.updatedAt)
                                        visible: rel.length > 0
                                        text: rel
                                        color: root.accentColor
                                        font.pixelSize: 10
                                    }
                                }
                            }
                        }

                        MouseArea {
                            id: recentMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.launchCapture(["session", recentCard.modelData.sessionDir])
                        }
                    }
                }
            }
        }
    }
}
