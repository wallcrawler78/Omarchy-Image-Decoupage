pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

Panel {
    id: root
    moduleName: "io.github.wallcrawler78.omarchy-image-decoupage"
    ipcTarget: "decoupage"
    manageIpc: false

    property bool centredOnBar: false
    property bool cursorActive: false
    property int cursorIndex: 0
    property double nowSec: Date.now() / 1000
    property var recentSessions: []

    readonly property color foreground: bar ? bar.foreground : Commons.Color.foreground
    readonly property color dim: Qt.darker(foreground, 1.55)
    readonly property color accentColor: Commons.Color.accent ? Commons.Color.accent : "#7aa2f7"
    readonly property color surfaceColor: Qt.rgba(foreground.r, foreground.g, foreground.b, 0.05)
    readonly property string fontFamily: bar ? bar.fontFamily : Style.font.family

    readonly property real iconSizeSetting: Math.max(12, Math.min(24, Number(setting("iconSize", 18))))
    readonly property real barIconSize: {
        var base = Style.bar && Style.bar.iconSize > 0
            ? Math.max(Style.space(16), Style.bar.iconSize * 1.25)
            : Style.space(18);
        return Math.round(base * iconSizeSetting / 18);
    }

    readonly property var captureActions: [
        { id: "region",     mode: "region",     label: "Region",             sub: "Drag rectangle",       icon: "region",
          tip: "Region: Drag any custom rectangle on screen. Press Esc to cancel." },
        { id: "window",     mode: "window",     label: "Window",             sub: "Click a window",       icon: "window",
          tip: "Window: Click any visible window on your workspace to capture it cleanly. Press Esc to cancel." },
        { id: "fullscreen", mode: "fullscreen", label: "Fullscreen",         sub: "Active monitor",       icon: "fullscreen",
          tip: "Fullscreen: Immediately captures your entire focused display and opens it in Decoupage." },
        { id: "scroll",     mode: "scroll",     label: "Scroll (Long Page)", sub: "Auto-scroll · Pill-free", icon: "scroll",
          tip: "Full Page: Click a window or drag the page area, then keep mouse still while Decoupage auto-scrolls & stitches (move mouse to stop early)." },
        { id: "clipboard",  mode: "clipboard",  label: "From Clipboard",     sub: "Paste PNG",            icon: "clipboard",
          tip: "Clipboard: Opens the PNG image currently on your clipboard straight in Decoupage." },
        { id: "open",       mode: "open",       label: "Open Image...",      sub: "PNG / .decoupage",     icon: "open",
          tip: "Open: Choose an existing image file or resume a saved .decoupage session bundle." }
    ]

    readonly property string activeActionTip: {
        if (cursorActive && cursorIndex >= 0 && cursorIndex < captureActions.length) {
            return captureActions[cursorIndex].tip;
        }
        return "Tip: Hover a capture option for quick steps · Middle-click bar icon for default capture · Press F1 in editor for full guide.";
    }

    // Flat navigable list for keyboard cursor: 6 capture actions + recent sessions + settings.
    readonly property int totalCursorItems: captureActions.length + recentSessions.length + 1

    implicitWidth: button.implicitWidth
    implicitHeight: button.implicitHeight

    function inMiddleOfBar() {
        var window = root.QsWindow.window;
        if (!window) {
            return false;
        }
        var vertical = root.bar && root.bar.vertical;
        var at = root.mapToItem(null, root.width / 2, root.height / 2);
        var span = vertical ? window.height : window.width;
        var middle = vertical ? at.y : at.x;
        return span > 0 && middle > span / 3 && middle < span * 2 / 3;
    }

    function openPanel() {
        root.centredOnBar = root.inMiddleOfBar();
        root.open();
        if (root.centredOnBar) {
            Qt.callLater(function() {
                if (root.opened && root.bar && typeof root.bar.setCenterHoverRevealSuppressed === "function") {
                    root.bar.setCenterHoverRevealSuppressed(true);
                }
            });
        }
    }

    function togglePanel() {
        if (root.opened) {
            root.close();
        } else {
            root.openPanel();
        }
    }

    function moveCursor(dx, dy) {
        cursorActive = true;
        var total = root.totalCursorItems;
        if (total <= 0) {
            return;
        }
        var nActions = root.captureActions.length;
        var idx = cursorIndex;
        if (idx < nActions) {
            if (dx !== 0) {
                var col = idx % 2;
                var nextCol = Math.max(0, Math.min(1, col + dx));
                var candidate = idx - col + nextCol;
                if (candidate < nActions) {
                    idx = candidate;
                }
            }
            if (dy !== 0) {
                var nextIdx = idx + dy * 2;
                if (nextIdx >= 0 && nextIdx < nActions) {
                    idx = nextIdx;
                } else if (dy > 0) {
                    idx = nActions;
                }
            }
        } else {
            if (dy < 0 && idx === nActions) {
                idx = Math.max(0, nActions - 2);
            } else if (dy !== 0) {
                idx = Math.max(0, Math.min(total - 1, idx + dy));
            }
        }
        cursorIndex = Math.max(0, Math.min(total - 1, idx));
    }

    function activateIndex(idx) {
        var nActions = root.captureActions.length;
        if (idx >= 0 && idx < nActions) {
            root.launchCapture([root.captureActions[idx].mode]);
            return;
        }
        var recentIdx = idx - nActions;
        if (recentIdx >= 0 && recentIdx < root.recentSessions.length) {
            root.launchCapture(["session", root.recentSessions[recentIdx].sessionDir]);
            return;
        }
        root.launchCapture(["settings"]);
    }

    function recentFilePath() {
        var xdgData = Quickshell.env("XDG_DATA_HOME");
        if (xdgData && xdgData.length > 0) {
            return xdgData + "/omarchy-decoupage/recent.json";
        }
        var home = Quickshell.env("HOME");
        return (home && home.length > 0 ? home : "/tmp") + "/.local/share/omarchy-decoupage/recent.json";
    }

    function launchCapture(args) {
        var cmdArgs = Array.isArray(args) ? args : [args];
        root.close();
        Quickshell.execDetached([
            "/bin/sh",
            "-c",
            "cmd=$(command -v omarchy-decoupage-capture || printf '%s/.local/bin/omarchy-decoupage-capture' \"$HOME\"); exec \"$cmd\" \"$@\"",
            "omarchy-decoupage-capture"
        ].concat(cmdArgs));
    }

    function parseRecentJson() {
        try {
            var raw = recentFileView.text();
            if (!raw || raw.trim().length === 0) {
                root.recentSessions = [];
                return;
            }
            var parsed = JSON.parse(raw);
            if (!Array.isArray(parsed)) {
                root.recentSessions = [];
                return;
            }
            var out = [];
            for (var i = 0; i < parsed.length && out.length < 5; ++i) {
                var item = parsed[i];
                if (!item || !item.sessionDir) {
                    continue;
                }
                var fallbackTitle = String(item.sessionDir).split("/").filter(Boolean).pop() || "Session";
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

    function formatRelativeTime(isoString, nowSeconds) {
        if (!isoString || isoString.length === 0) {
            return "";
        }
        var parsedMs = Date.parse(isoString);
        if (isNaN(parsedMs)) {
            return "";
        }
        var diffSec = Math.max(0, Math.floor(nowSeconds - parsedMs / 1000));
        if (diffSec < 60) {
            return "just now";
        }
        var diffMin = Math.floor(diffSec / 60);
        if (diffMin < 60) {
            return diffMin + "m ago";
        }
        var diffHr = Math.floor(diffMin / 60);
        if (diffHr < 24) {
            return diffHr + "h ago";
        }
        var diffDays = Math.floor(diffHr / 24);
        if (diffDays < 7) {
            return diffDays + "d ago";
        }
        return isoString.slice(0, 10);
    }

    function colorToEncodedHex(colorValue, fallbackHex) {
        var s = colorValue ? colorValue.toString() : "";
        if (!s || s.length === 0) {
            s = fallbackHex;
        }
        // Qt's color.toString() can return #aarrggbb for translucent colors; strip alpha for SVG stroke.
        if (s.length === 9 && s.charAt(0) === "#") {
            s = "#" + s.slice(3);
        }
        return s.replace("#", "%23");
    }

    function svgIconUri(kind, strokeColor, accentOverride) {
        var hex = colorToEncodedHex(strokeColor, "#c0caf5");
        var acc = colorToEncodedHex(accentOverride || root.accentColor, "#7aa2f7");
        var body = "";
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
            + "fill='none' stroke='" + hex + "' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'>"
            + body + "</svg>";
    }

    onOpenedChanged: {
        if (!opened && centredOnBar && bar && typeof bar.setCenterHoverRevealSuppressed === "function") {
            bar.setCenterHoverRevealSuppressed(false);
        } else if (opened) {
            cursorActive = false;
            cursorIndex = 0;
            nowSec = Date.now() / 1000;
            panelFlick.contentY = 0;
            recentFileView.reload();
            Qt.callLater(function() { keyCatcher.forceActiveFocus(); });
        }
    }

    IpcHandler {
        target: root.ipcTarget
        function open(): void { root.openPanel(); }
        function close(): void { root.close(); }
        function show(): void { root.openPanel(); }
        function hide(): void { root.close(); }
        function toggle(): void { root.togglePanel(); }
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

    Timer {
        interval: 30000
        repeat: true
        running: root.opened
        onTriggered: root.nowSec = Date.now() / 1000
    }

    BarIconButton {
        id: button
        anchors.fill: parent
        bar: root.bar
        tooltipText: "Omarchy Image Decoupage"
        iconComponent: Component { Item {} }

        Image {
            x: Math.round((button.width - width) / 2)
            y: Math.round((button.height - height) / 2)
            width: root.barIconSize
            height: root.barIconSize
            sourceSize.width: Math.round(root.barIconSize * 2)
            sourceSize.height: Math.round(root.barIconSize * 2)
            fillMode: Image.PreserveAspectFit
            smooth: true
            mipmap: true
            source: root.svgIconUri(
                "decoupage",
                (button.hovered || root.opened) ? root.accentColor : root.barForeground,
                (button.hovered || root.opened) ? root.barForeground : root.accentColor
            )
        }

        onPressed: function(buttonCode) {
            if (buttonCode === Qt.MiddleButton) {
                root.launchCapture(["default"]);
            } else if (buttonCode === Qt.RightButton) {
                root.launchCapture(["settings"]);
            } else {
                root.togglePanel();
            }
        }
    }

    KeyboardPanel {
        id: panel
        anchorItem: button
        owner: root
        bar: root.bar
        open: root.opened
        centerOnBar: root.centredOnBar
        focusTarget: keyCatcher
        contentWidth: panel.fittedContentWidth(Style.space(360))
        contentHeight: panel.fittedContentHeight(contentCol.implicitHeight, Style.space(560))

        PanelKeyCatcher {
            id: keyCatcher
            anchors.fill: parent
            onMoveRequested: function(dx, dy) {
                if (!root.cursorActive) {
                    root.cursorActive = true;
                    return;
                }
                root.moveCursor(dx, dy);
            }
            onActivateRequested: {
                if (root.cursorActive) {
                    root.activateIndex(root.cursorIndex);
                }
            }
            onCloseRequested: root.close()
            onTabRequested: function(direction) { root.switchPanel(direction); }

            Flickable {
                id: panelFlick
                anchors.fill: parent
                contentWidth: width
                contentHeight: contentCol.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                interactive: contentHeight > height
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                Column {
                    id: contentCol
                    x: Style.space(2)
                    width: panelFlick.width - Style.space(4)
                    spacing: Style.space(10)

                    // Hero header
                    RowLayout {
                        width: parent.width
                        spacing: Style.space(10)

                        Item {
                            Layout.fillWidth: true
                            implicitHeight: heroBrandRow.implicitHeight

                            MouseArea {
                                id: heroMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.launchCapture(["editor"])
                            }

                            RowLayout {
                                id: heroBrandRow
                                anchors.fill: parent
                                spacing: Style.space(10)

                                BorderSurface {
                                    Layout.preferredWidth: Style.space(32)
                                    Layout.preferredHeight: Style.space(32)
                                    color: Qt.rgba(root.accentColor.r, root.accentColor.g, root.accentColor.b, heroMouse.containsMouse ? 0.24 : 0.14)
                                    borderSpec: Border.controlSpec("normal", root.foreground, root.accentColor)
                                    radius: Style.cornerRadius

                                    Image {
                                        anchors.centerIn: parent
                                        width: Style.space(18)
                                        height: Style.space(18)
                                        sourceSize.width: Math.round(Style.space(36))
                                        sourceSize.height: Math.round(Style.space(36))
                                        mipmap: true
                                        source: root.svgIconUri("decoupage", heroMouse.containsMouse ? root.accentColor : root.foreground, root.accentColor)
                                    }
                                }

                                Column {
                                    Layout.fillWidth: true
                                    spacing: Style.space(1)

                                    Text {
                                        textFormat: Text.PlainText
                                        text: "Image Decoupage"
                                        color: heroMouse.containsMouse ? root.accentColor : root.foreground
                                        font.family: root.fontFamily
                                        font.pixelSize: Style.font.subtitle
                                        font.bold: true
                                        width: parent.width
                                        elide: Text.ElideRight
                                    }

                                    Text {
                                        textFormat: Text.PlainText
                                        text: heroMouse.containsMouse ? "CLICK TO OPEN EDITOR" : "SLICE · SNAP · MARKUP · AI FILL"
                                        color: root.dim
                                        font.family: root.fontFamily
                                        font.pixelSize: Style.font.caption
                                        font.bold: true
                                        font.letterSpacing: 1.0
                                        width: parent.width
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }

                        CursorSurface {
                            id: settingsBtn
                            readonly property int itemIndex: root.captureActions.length + root.recentSessions.length
                            hasCursor: root.cursorActive && root.cursorIndex === itemIndex
                            foreground: root.foreground
                            Layout.preferredHeight: Style.space(28)
                            Layout.preferredWidth: settingsRow.implicitWidth + Style.space(16)

                            MouseArea {
                                id: settingsMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onEntered: {
                                    root.cursorActive = true;
                                    root.cursorIndex = settingsBtn.itemIndex;
                                }
                                onClicked: root.launchCapture(["settings"])
                            }

                            RowLayout {
                                id: settingsRow
                                anchors.centerIn: parent
                                spacing: Style.space(5)

                                Image {
                                    Layout.preferredWidth: Style.space(14)
                                    Layout.preferredHeight: Style.space(14)
                                    sourceSize.width: Math.round(Style.space(28))
                                    sourceSize.height: Math.round(Style.space(28))
                                    mipmap: true
                                    source: root.svgIconUri(
                                        "settings",
                                        (settingsBtn.hasCursor || settingsMouse.containsMouse) ? root.accentColor : root.foreground
                                    )
                                }

                                Text {
                                    textFormat: Text.PlainText
                                    text: "Settings"
                                    color: root.foreground
                                    font.family: root.fontFamily
                                    font.pixelSize: Style.font.caption
                                    font.bold: true
                                }
                            }
                        }
                    }

                    PanelSeparator { foreground: root.foreground }

                    Text {
                        textFormat: Text.PlainText
                        text: "CAPTURE & OPEN"
                        color: root.dim
                        font.family: root.fontFamily
                        font.pixelSize: Style.font.caption
                        font.bold: true
                        font.letterSpacing: 1.1
                    }

                    GridLayout {
                        width: parent.width
                        columns: 2
                        columnSpacing: Style.space(6)
                        rowSpacing: Style.space(6)

                        Repeater {
                            model: root.captureActions

                            delegate: CursorSurface {
                                id: actionCard
                                required property var modelData
                                required property int index

                                Layout.fillWidth: true
                                Layout.preferredHeight: Style.space(48)
                                hasCursor: root.cursorActive && root.cursorIndex === index
                                foreground: root.foreground

                                MouseArea {
                                    id: actionMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onEntered: {
                                        root.cursorActive = true;
                                        root.cursorIndex = actionCard.index;
                                    }
                                    onClicked: root.launchCapture([actionCard.modelData.mode])
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: Style.space(10)
                                    anchors.rightMargin: Style.space(8)
                                    spacing: Style.space(8)

                                    Image {
                                        Layout.preferredWidth: Style.space(16)
                                        Layout.preferredHeight: Style.space(16)
                                        sourceSize.width: Math.round(Style.space(32))
                                        sourceSize.height: Math.round(Style.space(32))
                                        mipmap: true
                                        source: root.svgIconUri(
                                            actionCard.modelData.icon,
                                            (actionCard.hasCursor || actionMouse.containsMouse) ? root.accentColor : root.foreground
                                        )
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: Style.space(1)

                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: actionCard.modelData.label
                                            color: root.foreground
                                            font.family: root.fontFamily
                                            font.pixelSize: Style.font.body
                                            font.bold: true
                                            elide: Text.ElideRight
                                        }

                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: actionCard.modelData.sub
                                            color: root.dim
                                            font.family: root.fontFamily
                                            font.pixelSize: Style.font.caption
                                            elide: Text.ElideRight
                                        }
                                    }
                                }
                            }
                        }
                    }

                    BorderSurface {
                        width: parent.width
                        implicitHeight: tipText.implicitHeight + Style.space(12)
                        color: root.surfaceColor
                        borderSpec: Border.controlSpec("normal", root.foreground, root.accentColor)
                        radius: Style.cornerRadius

                        Text {
                            id: tipText
                            textFormat: Text.PlainText
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: Style.space(8)
                            anchors.rightMargin: Style.space(8)
                            text: root.activeActionTip
                            color: root.dim
                            font.family: root.fontFamily
                            font.pixelSize: Style.font.caption
                            wrapMode: Text.WordWrap
                        }
                    }

                    PanelSeparator { foreground: root.foreground }

                    RowLayout {
                        width: parent.width

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: "RECENT SESSIONS"
                            color: root.dim
                            font.family: root.fontFamily
                            font.pixelSize: Style.font.caption
                            font.bold: true
                            font.letterSpacing: 1.1
                        }

                        Text {
                            textFormat: Text.PlainText
                            visible: root.recentSessions.length > 0
                            text: root.recentSessions.length + " saved"
                            color: root.dim
                            font.family: root.fontFamily
                            font.pixelSize: Style.font.caption
                        }
                    }

                    BorderSurface {
                        visible: root.recentSessions.length === 0
                        width: parent.width
                        implicitHeight: Style.space(42)
                        color: root.surfaceColor
                        borderSpec: Border.controlSpec("normal", root.foreground, root.accentColor)
                        radius: Style.cornerRadius

                        Text {
                            textFormat: Text.PlainText
                            anchors.centerIn: parent
                            text: "No recent .decoupage sessions yet"
                            color: root.dim
                            font.family: root.fontFamily
                            font.pixelSize: Style.font.caption
                        }
                    }

                    Column {
                        visible: root.recentSessions.length > 0
                        width: parent.width
                        spacing: Style.space(4)

                        Repeater {
                            model: root.recentSessions

                            delegate: CursorSurface {
                                id: recentCard
                                required property var modelData
                                required property int index
                                readonly property int itemIndex: root.captureActions.length + index

                                width: parent ? parent.width : implicitWidth
                                implicitHeight: Style.space(48)
                                hasCursor: root.cursorActive && root.cursorIndex === itemIndex
                                foreground: root.foreground

                                MouseArea {
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onEntered: {
                                        root.cursorActive = true;
                                        root.cursorIndex = recentCard.itemIndex;
                                    }
                                    onClicked: root.launchCapture(["session", recentCard.modelData.sessionDir])
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.margins: Style.space(6)
                                    spacing: Style.space(8)

                                    Rectangle {
                                        Layout.preferredWidth: Style.space(34)
                                        Layout.preferredHeight: Style.space(34)
                                        radius: Math.max(4, Style.cornerRadius - 2)
                                        clip: true
                                        color: root.surfaceColor
                                        border.width: 1
                                        border.color: Qt.rgba(root.foreground.r, root.foreground.g, root.foreground.b, 0.14)

                                        Image {
                                            id: thumbImg
                                            anchors.fill: parent
                                            fillMode: Image.PreserveAspectCrop
                                            asynchronous: true
                                            source: recentCard.modelData.thumbPath.length > 0
                                                ? ("file://" + recentCard.modelData.thumbPath)
                                                : ""
                                            visible: status === Image.Ready
                                        }

                                        Image {
                                            anchors.centerIn: parent
                                            width: Style.space(16)
                                            height: Style.space(16)
                                            sourceSize.width: Math.round(Style.space(16))
                                            sourceSize.height: Math.round(Style.space(16))
                                            visible: !thumbImg.visible
                                            source: root.svgIconUri("decoupage", root.dim, root.accentColor)
                                        }
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: Style.space(1)

                                        Text {
                                            textFormat: Text.PlainText
                                            Layout.fillWidth: true
                                            text: recentCard.modelData.title
                                            color: root.foreground
                                            font.family: root.fontFamily
                                            font.pixelSize: Style.font.body
                                            font.bold: true
                                            elide: Text.ElideRight
                                        }

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: Style.space(6)

                                            Text {
                                                textFormat: Text.PlainText
                                                Layout.fillWidth: true
                                                text: recentCard.modelData.chunkCount + " chunks · " + recentCard.modelData.revisionCount + " rev"
                                                color: root.dim
                                                font.family: root.fontFamily
                                                font.pixelSize: Style.font.caption
                                                elide: Text.ElideRight
                                            }

                                            Text {
                                                textFormat: Text.PlainText
                                                readonly property string rel: root.formatRelativeTime(recentCard.modelData.updatedAt, root.nowSec)
                                                visible: rel.length > 0
                                                text: rel
                                                color: root.accentColor
                                                font.family: root.fontFamily
                                                font.pixelSize: Style.font.caption
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
