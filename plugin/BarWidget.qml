import QtQuick
import Quickshell.Io
import qs.Commons as Commons
import qs.Ui as Ui

Ui.BarWidget {
    id: root

    moduleName: "io.github.wallcrawler78.omarchy-image-decoupage"

    readonly property bool opened: panelLoader.item ? panelLoader.item.opened === true : false

    function open() {
        if (panelLoader.item && typeof panelLoader.item.open === "function") {
            panelLoader.item.open();
        }
    }

    function close() {
        if (panelLoader.item && typeof panelLoader.item.close === "function") {
            panelLoader.item.close();
        }
    }

    function toggle() {
        if (panelLoader.item && typeof panelLoader.item.toggle === "function") {
            panelLoader.item.toggle();
        } else {
            launchCapture("default");
        }
    }

    function injectPanel() {
        var target = panelLoader.item;
        if (!target) {
            return;
        }
        if ("bar" in target) {
            target.bar = root.bar;
        }
        if ("settings" in target) {
            target.settings = root.settings;
        }
        if ("anchorItem" in target) {
            target.anchorItem = button;
        }
        if ("hostWidget" in target) {
            target.hostWidget = root;
        }
    }

    function colorHex(colorValue, fallbackHex) {
        if (!colorValue) {
            return fallbackHex;
        }
        var s = colorValue.toString();
        return s.length > 0 ? s : fallbackHex;
    }

    function encodedColor(colorValue, fallbackHex) {
        return colorHex(colorValue, fallbackHex).replace("#", "%23");
    }

    function decoupageSvgDataUri(strokeColor, accentColor) {
        var mainHex = encodedColor(strokeColor, "%23c0caf5");
        var accHex = encodedColor(accentColor, "%237aa2f7");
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

    function launchCapture(mode) {
        var arg = mode && mode.length > 0 ? mode : "default";
        captureProc.command = [
            "/bin/sh",
            "-c",
            "cmd=$(command -v omarchy-decoupage-capture || printf '%s/.local/bin/omarchy-decoupage-capture' \"$HOME\"); exec \"$cmd\" \"$@\"",
            "omarchy-decoupage-capture",
            arg
        ];
        captureProc.startDetached();
    }

    onBarChanged: injectPanel()
    onSettingsChanged: injectPanel()

    implicitWidth: button.implicitWidth
    implicitHeight: button.implicitHeight

    Process {
        id: captureProc
    }

    Loader {
        id: panelLoader
        active: true
        source: Qt.resolvedUrl("Panel.qml")
        visible: false
        onLoaded: {
            root.injectPanel();
            Qt.callLater(root.injectPanel);
        }
    }

    readonly property color baseForeground: {
        if (root.bar && root.bar.foreground) {
            return root.bar.foreground;
        }
        return Commons.Color.foreground ? Commons.Color.foreground : "#c0caf5";
    }

    readonly property color baseAccent: {
        if (root.bar && root.bar.accent) {
            return root.bar.accent;
        }
        return Commons.Color.accent ? Commons.Color.accent : "#7aa2f7";
    }

    Ui.WidgetButton {
        id: button
        anchors.fill: parent
        bar: root.bar
        implicitWidth: 28
        implicitHeight: 26
        tooltipText: "Omarchy Image Decoupage"

        onPressed: function(b) {
            if (b === Qt.MiddleButton) {
                root.launchCapture("default");
            } else if (b === Qt.LeftButton) {
                root.toggle();
            }
        }
    }

    Image {
        id: iconImg
        anchors.centerIn: button
        z: 2
        width: 18
        height: 18
        sourceSize.width: 18
        sourceSize.height: 18
        fillMode: Image.PreserveAspectFit
        smooth: true
        source: root.decoupageSvgDataUri(
            (button.hovered || root.opened) ? root.baseAccent : root.baseForeground,
            (button.hovered || root.opened) ? root.baseForeground : root.baseAccent
        )
    }
}
