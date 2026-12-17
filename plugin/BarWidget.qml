import QtQuick
import QtQuick.Controls
import Quickshell.Io
import qs.Commons as Commons

Item {
    id: root

    property var pluginApi: null
    property var api: null
    readonly property string tooltipText: "Omarchy Image Decoupage"

    implicitWidth: button.implicitWidth
    implicitHeight: button.implicitHeight

    function resolvedApi() {
        if (typeof PluginBarApi !== "undefined" && PluginBarApi) {
            return PluginBarApi;
        }
        if (root.pluginApi) {
            return root.pluginApi;
        }
        if (root.api) {
            return root.api;
        }
        return null;
    }

    function isPanelOpen() {
        const hostApi = resolvedApi();
        return !!(hostApi && hostApi.panelOpen === true);
    }

    function colorHex(colorValue, fallbackHex) {
        if (!colorValue) {
            return fallbackHex;
        }
        const s = colorValue.toString();
        return s.length > 0 ? s : fallbackHex;
    }

    function encodedColor(colorValue, fallbackHex) {
        return colorHex(colorValue, fallbackHex).replace("#", "%23");
    }

    function decoupageSvgDataUri(strokeColor, accentColor) {
        const mainHex = encodedColor(strokeColor, "%23c0caf5");
        const accHex = encodedColor(accentColor, "%237aa2f7");
        return "data:image/svg+xml;utf8,"
            + "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' width='24' height='24' "
            + "fill='none' stroke='" + mainHex + "' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'>"
            + "<rect x='3.5' y='3.5' width='8' height='7' rx='1.5'/>"
            + "<rect x='12.5' y='13.5' width='8' height='7' rx='1.5' stroke='" + accHex + "'/>"
            + "<path d='M14.5 4.5h5a1 1 0 0 1 1 1v4'/>"
            + "<path d='M9.5 19.5h-5a1 1 0 0 1-1-1v-4'/>"
            + "<path d='M3 12h18' stroke-dasharray='2.2 2.4'/>"
            + "</svg>";
    }

    function togglePanel() {
        const hostApi = resolvedApi();
        if (hostApi) {
            if (typeof hostApi.togglePanel === "function") {
                hostApi.togglePanel();
                return;
            }
            if (typeof hostApi.openPanel === "function" && typeof hostApi.closePanel === "function") {
                if (isPanelOpen()) {
                    hostApi.closePanel();
                } else {
                    hostApi.openPanel();
                }
                return;
            }
            if (typeof hostApi.toggle === "function") {
                hostApi.toggle();
                return;
            }
        }
        launchCapture("default");
    }

    function launchCapture(mode) {
        const arg = mode && mode.length > 0 ? mode : "default";
        captureProc.command = [
            "/bin/sh",
            "-c",
            "cmd=$(command -v omarchy-decoupage-capture || printf '%s/.local/bin/omarchy-decoupage-capture' \"$HOME\"); exec \"$cmd\" \"$@\"",
            "omarchy-decoupage-capture",
            arg
        ];
        captureProc.startDetached();
    }

    Process {
        id: captureProc
    }

    readonly property color baseForeground: {
        const hostApi = resolvedApi();
        if (hostApi && hostApi.iconColor) {
            return hostApi.iconColor;
        }
        if (hostApi && hostApi.foreground) {
            return hostApi.foreground;
        }
        return Commons.Color.foreground ? Commons.Color.foreground : "#c0caf5";
    }

    readonly property color baseAccent: {
        const hostApi = resolvedApi();
        if (hostApi && hostApi.accent) {
            return hostApi.accent;
        }
        return Commons.Color.accent ? Commons.Color.accent : "#7aa2f7";
    }

    readonly property color activeIconTint: (mouseArea.containsMouse || isPanelOpen()) ? baseAccent : baseForeground

    Rectangle {
        id: button
        implicitWidth: 28
        implicitHeight: 26
        radius: Commons.Style.cornerRadius !== undefined ? Math.min(Commons.Style.cornerRadius, 6) : 6
        color: {
            if (mouseArea.pressed) {
                return Qt.rgba(root.baseAccent.r, root.baseAccent.g, root.baseAccent.b, 0.24);
            }
            if (mouseArea.containsMouse || root.isPanelOpen()) {
                return Qt.rgba(root.baseAccent.r, root.baseAccent.g, root.baseAccent.b, 0.14);
            }
            return "transparent";
        }
        border.width: root.isPanelOpen() ? 1 : 0
        border.color: Qt.rgba(root.baseAccent.r, root.baseAccent.g, root.baseAccent.b, 0.45)

        Behavior on color {
            ColorAnimation { duration: 120 }
        }

        Image {
            id: iconImg
            anchors.centerIn: parent
            width: 18
            height: 18
            sourceSize.width: 18
            sourceSize.height: 18
            fillMode: Image.PreserveAspectFit
            smooth: true
            source: root.decoupageSvgDataUri(
                root.activeIconTint,
                (mouseArea.containsMouse || root.isPanelOpen()) ? root.baseForeground : root.baseAccent
            )
        }

        MouseArea {
            id: mouseArea
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.MiddleButton
            cursorShape: Qt.PointingHandCursor

            onClicked: function(mouse) {
                if (mouse.button === Qt.MiddleButton) {
                    root.launchCapture("default");
                } else {
                    root.togglePanel();
                }
            }
        }

        ToolTip.visible: mouseArea.containsMouse
        ToolTip.delay: 450
        ToolTip.text: root.tooltipText
    }
}
