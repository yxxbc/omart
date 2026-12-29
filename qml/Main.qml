import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

ApplicationWindow {
    id: root
    visible: true
    width: 1400
    height: 900
    minimumWidth: 1040
    minimumHeight: 660
    title: qsTr("omart")
    color: theme.background

    // ---------------------------------------------------------------- state
    property string source: appOptions.source === "registry" ? "registry" : "catalog"
    property string query: appOptions.query || ""
    property string category: ""
    property string kind: ""
    property string sortKey: source === "registry" ? "downloads" : "relevance"
    property bool onlyInstalled: false
    property var detail: ({})
    property int detailRow: -1
    property string toast: ""
    property bool autoOpened: false
    property var helpReturnFocus: null

    readonly property var activeModel: source === "registry" ? registry : catalog
    readonly property int activeCount: source === "registry" ? registry.count : catalog.count
    readonly property int activeTotal: source === "registry" ? registry.total : catalog.total
    readonly property bool activeLoading: source === "registry" ? registry.loading : catalog.loading
    readonly property string activeError: source === "registry" ? registry.error : catalog.error
    readonly property bool detailOpen: detailRow >= 0 && (detail.id || "").length > 0
    readonly property bool hasActiveFilters: query.length > 0 || category.length > 0 || kind.length > 0
                                            || onlyInstalled || (source === "registry" && registry.tag.length > 0)

    // Type scale follows `omarchy display text size` (theme.textSize, 12 px by default).
    readonly property int fsStatus: theme.textSize - 2
    readonly property int fsSmall: theme.textSize - 1
    readonly property int fsMeta: theme.textSize
    readonly property int fsBody: theme.textSize + 1
    readonly property int fsCard: theme.textSize + 2
    readonly property int fsBrand: theme.textSize + 4
    readonly property int fsTitle: theme.textSize + 10

    // Single-key shortcuts are off while the search field has the keyboard.
    readonly property bool typing: searchInput.activeFocus || settingsDialog.opened || updatesDialog.opened

    readonly property var shortcutList: [
        { keys: "Ctrl+F  /", action: qsTr("Focus the search field and select all") },
        { keys: "↑ ↓ ← →", action: qsTr("Move the selected card") },
        { keys: "Home  End", action: qsTr("First / last card") },
        { keys: "PageUp  PageDown", action: qsTr("Move one page") },
        { keys: "Enter  Space", action: qsTr("Open the selected plugin's card") },
        { keys: "Space", action: qsTr("Card focused: close the card") },
        { keys: "Enter", action: qsTr("Card focused: install / update") },
        { keys: "Tab", action: qsTr("In the detail card: move focus to the preview image and back") },
        { keys: "+ − 0 1", action: qsTr("Preview image focused: zoom in / out / fit / 100%") },
        { keys: "Esc", action: qsTr("Clear search / close the card / back to the grid") },
        { keys: "Ctrl+R", action: qsTr("Refresh the list") },
        { keys: "Ctrl+1  Ctrl+2", action: qsTr("Community catalog / official registry") },
        { keys: "Ctrl+,", action: qsTr("Settings") },
        { keys: "Ctrl+U", action: qsTr("Updates") },
        { keys: "?", action: qsTr("Show or hide this sheet") },
        { keys: "Q", action: qsTr("Quit (Ctrl+Q while typing)") }
    ]

    readonly property var sortOptions: source === "registry"
        ? [["downloads", qsTr("Downloads")], ["trending", qsTr("Trending")], ["rating", qsTr("Rating")], ["updated", qsTr("Updated")], ["newest", qsTr("Newest")], ["name", qsTr("Name")]]
        : [["relevance", qsTr("Relevance")], ["stars", qsTr("Stars")], ["newest", qsTr("Newest")], ["updated", qsTr("Updated")], ["name", qsTr("Name")]]

    readonly property var categoryList: {
        var cs = source === "registry" ? registry.categories : catalog.categories;
        var out = [];
        for (var i = 0; i < cs.length; ++i) {
            var c = cs[i];
            out.push({
                value: c.value,
                label: source === "registry" ? (c.label || c.value) : c.value,
                count: c.count
            });
        }
        return out;
    }

    readonly property var kindChips: {
        var ks = catalog.kinds;
        var out = [];
        for (var i = 0; i < Math.min(ks.length, 8); ++i)
            out.push({ value: ks[i].value, label: ks[i].value, count: ks[i].count });
        return out;
    }

    // ------------------------------------------------------- keyboard shortcuts
    // The single-key shortcuts (`?`, `Q`) live in rootItem's Keys.onPressed
    // below, next to `/`: a QML Shortcut whose `enabled` flag is toggled while
    // the search field is typing does not come back in Qt 6, and the Keys
    // handler also works while the floating card or its image owns the focus.
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Meta+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+F"; onActivated: root.focusSearch() }
    Shortcut { sequence: "Meta+F"; onActivated: root.focusSearch() }
    Shortcut { sequence: "Ctrl+R"; onActivated: root.refresh() }
    Shortcut { sequence: "Meta+R"; onActivated: root.refresh() }
    Shortcut { sequence: "Ctrl+1"; onActivated: root.setSource("catalog") }
    Shortcut { sequence: "Meta+1"; onActivated: root.setSource("catalog") }
    Shortcut { sequence: "Ctrl+2"; onActivated: root.setSource("registry") }
    Shortcut { sequence: "Meta+2"; onActivated: root.setSource("registry") }
    Shortcut { sequence: "Ctrl+,"; onActivated: settingsDialog.open() }
    Shortcut { sequence: "Ctrl+U"; onActivated: updatesDialog.open() }

    // The floating card is modal: as soon as it is on screen the keyboard
    // belongs to it (Space/Enter then runs its main action, Esc closes it).
    onDetailOpenChanged: {
        if (detailOpen) {
            Qt.callLater(function() {
                if (root.detailOpen)
                    detailPane.forceActiveFocus();
            });
        }
    }

    // ---------------------------------------------------------------- logic
    function setSource(s) {
        if (source === s)
            return;
        source = s;
        category = "";
        kind = "";
        sortKey = s === "registry" ? "downloads" : "relevance";
        closeDetail();
        catalog.sort = s === "catalog" ? sortKey : catalog.sort;
        registry.sort = s === "registry" ? sortKey : registry.sort;
        if (s === "registry" && registry.count === 0 && !registry.loading)
            registry.reload();
    }

    function refresh() {
        if (source === "catalog")
            catalog.reload();
        else
            registry.reload();
        installed.refresh();
    }

    function clearFilters() {
        query = "";
        category = "";
        kind = "";
        onlyInstalled = false;
        registry.tag = "";
    }

    function closeDetail() {
        var wasOpen = detailOpen;
        // Tell the overlay first: it holds itself up for the fade-out while
        // the detail state below is being cleared.
        if (wasOpen)
            detailOverlay.close();
        detailRow = -1;
        detail = ({});
        // Closing the card hands the keyboard back to the grid.
        if (wasOpen)
            focusGrid();
    }

    function toggleHelp() {
        if (help.opened) {
            help.close();
            return;
        }
        helpReturnFocus = rootItem.activeItem();
        help.open();
    }

    function openRow(row, modelObj) {
        if (!modelObj || row < 0 || row >= modelObj.count)
            return;
        var d = modelObj.get(row);
        if (!d || !d.id)
            return;
        detailRow = row;
        detail = d;
        detailOverlay.open();
        if (grid.currentIndex !== row)
            grid.currentIndex = row;
        if (source === "registry" && d.publisher && d.name)
            registry.requestDetail(d.publisher, d.name);
    }

    // Mouse click on a card: the keyboard cursor follows the click.
    function activateCard(index) {
        grid.forceActiveFocus();
        grid.currentIndex = index;
        openRow(index, activeModel);
    }

    function openCurrent() {
        if (grid.currentIndex < 0 || grid.currentIndex >= grid.count)
            return;
        openRow(grid.currentIndex, activeModel);
    }

    // Keyboard cursor: move to an absolute index and keep the card in view.
    function moveGridCursor(index) {
        if (grid.count <= 0)
            return;
        grid.currentIndex = Math.max(0, Math.min(grid.count - 1, index));
        grid.positionViewAtIndex(grid.currentIndex, GridView.Contain);
    }

    function focusSearch() {
        if (help.opened)
            help.close();
        // The search field sits behind the floating card's scrim.
        if (detailOpen)
            closeDetail();
        searchInput.forceActiveFocus();
        searchInput.selectAll();
    }

    // Focus rule: the search field owns the keyboard at startup, Esc hands it
    // to the grid; Esc in the grid (or in the floating card) closes the card.
    function focusGrid() {
        if (grid.count <= 0)
            return;
        if (grid.currentIndex < 0 || grid.currentIndex >= grid.count)
            grid.currentIndex = (detailRow >= 0 && detailRow < grid.count) ? detailRow : 0;
        grid.forceActiveFocus();
        grid.positionViewAtIndex(grid.currentIndex, GridView.Contain);
    }

    function refreshDetail() {
        if (detailRow < 0 || !detail.id)
            return;
        var base = activeModel.get(detailRow);
        if (!base || base.id !== detail.id) {
            recheckDetail();
            return;
        }
        var merged = Object.assign({}, detail);
        for (var k in base) {
            var v = base[k];
            // The registry base row has no license; do not wipe one that the
            // detail request supplied.
            if (typeof v === "string" && v.length === 0 && typeof merged[k] === "string" && merged[k].length > 0)
                continue;
            merged[k] = v;
        }
        detail = merged;
    }

    // Close the detail card when its plugin is no longer part of the result
    // set (search / category / kind / filter change); a refresh of the same
    // list keeps it open because the row still maps to the same plugin.
    function recheckDetail() {
        if (detailRow < 0 || !detail.id)
            return;
        var m = activeModel;
        var n = m.count;
        if (n === 0) {
            if (m.loading)
                return;
            closeDetail();
            return;
        }
        if (detailRow < n) {
            var cur = m.get(detailRow);
            if (cur && cur.id === detail.id)
                return;
        }
        // The row shifted (sort/filter): look for the plugin elsewhere.
        var found = -1;
        var limit = Math.min(n, 2000);
        for (var i = 0; i < limit; ++i) {
            if (i === detailRow)
                continue;
            var row = m.get(i);
            if (row && row.id === detail.id) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            closeDetail();
            return;
        }
        detailRow = found;
        grid.currentIndex = found;
    }

    function showToast(msg) {
        toast = msg;
        toastTimer.restart();
    }

    function doInstall() {
        if (!detail.id)
            return;
        if (source === "registry") {
            installer.installRegistry(detail.publisher, detail.name, detail.version || "", detail.id, registry.baseUrl);
        } else {
            var url = installer.gitUrlFromCommand(detail.installCommand || "");
            installer.installLegacy(detail.id, url);
        }
    }

    function doRemove() {
        if (detail.id)
            installer.removePlugin(detail.id);
    }

    function doUpdate() {
        if (detail.id)
            installer.updatePlugin(detail.id);
    }

    onQueryChanged: queryDebounce.restart()
    onCategoryChanged: {
        catalog.category = category;
        registry.category = category;
    }
    onKindChanged: catalog.kind = kind;
    onOnlyInstalledChanged: catalog.onlyInstalled = onlyInstalled
    onSourceChanged: {
        if (source === "registry" && registry.count === 0 && !registry.loading)
            registry.reload();
    }
    onSortKeyChanged: {
        if (source === "catalog")
            catalog.sort = sortKey;
        else
            registry.sort = sortKey;
        Qt.callLater(function() {
            for (var i = 0; i < root.sortOptions.length; ++i) {
                if (root.sortOptions[i][0] === root.sortKey) {
                    sortBox.currentIndex = i;
                    break;
                }
            }
        });
    }

    Timer {
        id: queryDebounce
        interval: 130
        onTriggered: {
            catalog.search = root.query;
            registry.search = root.query;
        }
    }

    Timer {
        id: toastTimer
        interval: 4500
        onTriggered: root.toast = ""
    }

    Connections {
        target: registry
        function onDetailReady(d) {
            if (root.source === "registry" && root.detail.slug && d.slug === root.detail.slug)
                root.detail = d;
        }
        function onDetailFailed(slug, err) {
            root.showToast(err);
        }
    }

    Connections {
        target: installed
        function onChanged() {
            root.refreshDetail();
        }
    }

    Connections {
        target: installer
        function onFinished(id, ok, message) {
            root.showToast(ok ? (qsTr("Done: ") + id) : (qsTr("Failed: ") + message));
            root.refreshDetail();
        }
    }

    Connections {
        target: catalog
        function onCountChanged() {
            if (root.source === "catalog")
                Qt.callLater(root.recheckDetail);
            if (!root.autoOpened && appOptions.row >= 0 && catalog.count > 0 && root.source === "catalog") {
                root.autoOpened = true;
                root.openRow(Math.min(appOptions.row, catalog.count - 1), catalog);
            }
        }
        function onLoadingChanged() {
            if (root.source === "catalog")
                root.recheckDetail();
        }
    }

    Connections {
        target: registry
        function onCountChanged() {
            if (root.source === "registry")
                Qt.callLater(root.recheckDetail);
            if (!root.autoOpened && appOptions.row >= 0 && registry.count > 0 && root.source === "registry") {
                root.autoOpened = true;
                root.openRow(Math.min(appOptions.row, registry.count - 1), registry);
            }
        }
        function onLoadingChanged() {
            if (root.source === "registry")
                root.recheckDetail();
        }
    }

    // ---------------------------------------------------------------- layout
    Item {
        id: rootItem
        objectName: "rootItem"
        anchors.fill: parent

        // The window's active focus item (evaluated in an Item's scope so the
        // Window attached property resolves).
        function activeItem() {
            return Window.activeFocusItem;
        }

        // Keys that reach here were not handled by the focused item, so typing,
        // IME and cursor movement inside the search field stay untouched.
        Keys.onPressed: function(event) {
            var plain = (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) === 0;
            if (event.key === Qt.Key_Slash && !root.typing && plain) {
                root.focusSearch();
                event.accepted = true;
            } else if (event.key === Qt.Key_Question && !root.typing) {
                root.toggleHelp();
                event.accepted = true;
            } else if (event.key === Qt.Key_Q && !root.typing && plain) {
                Qt.quit();
                event.accepted = true;
            } else if (event.key === Qt.Key_Escape) {
                if (root.detailOpen) {
                    root.closeDetail();
                    event.accepted = true;
                }
            }
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // ---- top bar ------------------------------------------------
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 62
                color: theme.colors.bgAlt

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    spacing: 14

                    Row {
                        spacing: 8
                        Text {
                            text: "◆"
                            color: theme.colors.accent
                            font.pixelSize: root.fsBrand
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Text {
                            text: qsTr("omart")
                            color: theme.colors.fg
                            font.pixelSize: root.fsBrand
                            font.bold: true
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }

                    // source switch
                    Rectangle {
                        Layout.preferredHeight: 36
                        Layout.preferredWidth: sourceRow.implicitWidth + 6
                        radius: theme.radius
                        color: theme.colors.card
                        border.width: 1
                        border.color: theme.colors.border

                        Row {
                            id: sourceRow
                            anchors.centerIn: parent
                            spacing: 2
                            Repeater {
                                model: [["catalog", qsTr("Community Catalog")], ["registry", qsTr("Official Registry")]]
                                Rectangle {
                                    width: tabText.implicitWidth + 22
                                    height: 28
                                    radius: Math.min(4, theme.radius)
                                    color: root.source === modelData[0] ? theme.colors.accent
                                         : (tabMouse.containsMouse ? theme.colors.cardHover : "transparent")
                                    Text {
                                        id: tabText
                                        anchors.centerIn: parent
                                        text: modelData[1]
                                        color: root.source === modelData[0] ? theme.colors.accentText : theme.colors.fgMuted
                                        font.pixelSize: root.fsMeta
                                        font.bold: root.source === modelData[0]
                                    }
                                    MouseArea {
                                        id: tabMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: root.setSource(modelData[0])
                                    }
                                }
                            }
                        }
                    }

                    // search (340 px normally; it is the only shrinkable item in
                    // this row, so it gives way at the minimum window width)
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 340
                        Layout.maximumWidth: 340
                        Layout.minimumWidth: 180
                        Layout.preferredHeight: 36
                        radius: theme.radius
                        color: theme.colors.card
                        border.width: 1
                        border.color: searchInput.activeFocus ? theme.colors.accent : theme.colors.border

                        TextInput {
                            id: searchInput
                            objectName: "searchInput"
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 30
                            verticalAlignment: TextInput.AlignVCenter
                            color: theme.colors.fg
                            selectionColor: theme.colors.accent
                            selectedTextColor: theme.colors.accentText
                            font.pixelSize: root.fsBody
                            text: root.query
                            onTextEdited: root.query = text
                            Keys.onEscapePressed: function(event) {
                                if (root.query.length > 0) {
                                    root.query = "";
                                    event.accepted = true;
                                } else {
                                    root.focusGrid();
                                    event.accepted = true;
                                }
                            }
                        }
                        Text {
                            anchors.left: parent.left
                            anchors.leftMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            visible: searchInput.text.length === 0
                            text: qsTr("Search plugins, authors, tags…")
                            color: theme.colors.fgDim
                            font.pixelSize: root.fsBody
                        }
                        Text {
                            id: clearIcon
                            anchors.right: parent.right
                            anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            visible: searchInput.text.length > 0
                            text: "✕"
                            color: clearBtn.containsMouse ? theme.colors.fg : theme.colors.fgMuted
                            font.pixelSize: root.fsMeta
                            MouseArea {
                                id: clearBtn
                                anchors.fill: parent
                                anchors.margins: -6
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    root.query = "";
                                    searchInput.forceActiveFocus();
                                }
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // sort
                    ComboBox {
                        id: sortBox
                        objectName: "sortBox"
                        Layout.preferredWidth: 140
                        Layout.preferredHeight: 36
                        model: root.sortOptions.map(function(o) { return o[1] })
                        onActivated: function(index) { root.sortKey = root.sortOptions[index][0] }

                        HoverHandler { id: sortHover }

                        background: Rectangle {
                            radius: theme.radius
                            color: sortHover.hovered ? theme.colors.cardHover : theme.colors.card
                            border.width: 1
                            border.color: sortBox.activeFocus ? theme.colors.accent
                                         : (sortHover.hovered ? theme.colors.borderStrong : theme.colors.border)
                        }
                        contentItem: Text {
                            leftPadding: 12
                            rightPadding: 12
                            text: sortBox.displayText + "  ▾"
                            color: theme.colors.fg
                            font.pixelSize: root.fsBody
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                        }
                        delegate: ItemDelegate {
                            width: sortBox.width
                            contentItem: Text {
                                text: modelData
                                color: theme.colors.fg
                                font.pixelSize: root.fsBody
                                verticalAlignment: Text.AlignVCenter
                            }
                            background: Rectangle {
                                color: hovered ? theme.colors.chip : theme.colors.bgAlt
                            }
                        }
                    }

                    // refresh
                    Rectangle {
                        Layout.preferredWidth: 36
                        Layout.preferredHeight: 36
                        radius: theme.radius
                        color: refreshMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                        border.width: 1
                        border.color: refreshMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border
                        Text {
                            anchors.centerIn: parent
                            text: "⟳"
                            color: refreshMouse.containsMouse ? theme.colors.fg : theme.colors.fgMuted
                            font.pixelSize: root.fsBrand
                            transformOrigin: Item.Center
                            RotationAnimator on rotation {
                                from: 0
                                to: 360
                                duration: 800
                                loops: Animation.Infinite
                                running: root.activeLoading
                            }
                        }
                        MouseArea {
                            id: refreshMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.refresh()
                        }
                    }

                    // settings + updates buttons
                    Row {
                        spacing: 6
                        Layout.alignment: Qt.AlignVCenter

                        Rectangle {
                            objectName: "updatesButton"
                            width: 36
                            height: 36
                            radius: theme.radius
                            color: updatesBtnMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                            border.width: 1
                            border.color: updatesBtnMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border
                            Text {
                                anchors.centerIn: parent
                                text: "⟳"
                                color: updatesBtnMouse.containsMouse ? theme.colors.fg : theme.colors.fgMuted
                                font.pixelSize: root.fsBrand
                            }
                            Rectangle {
                                readonly property int badgeCount: updates.pluginUpdatesCount + (updates.appUpdateAvailable ? 1 : 0)
                                visible: badgeCount > 0
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.rightMargin: -4
                                anchors.topMargin: -4
                                width: 16
                                height: 16
                                radius: 8
                                color: theme.colors.accent
                                Text {
                                    anchors.centerIn: parent
                                    text: String(parent.badgeCount)
                                    color: theme.colors.accentText
                                    font.pixelSize: Math.max(9, theme.textSize - 3)
                                    font.bold: true
                                }
                            }
                            MouseArea {
                                id: updatesBtnMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: updatesDialog.open()
                            }
                            ToolTip.visible: updatesBtnMouse.containsMouse
                            ToolTip.delay: 500
                            ToolTip.text: qsTr("Updates (Ctrl+U)")
                        }

                        Rectangle {
                            objectName: "settingsButton"
                            width: 36
                            height: 36
                            radius: theme.radius
                            color: settingsBtnMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                            border.width: 1
                            border.color: settingsBtnMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border
                            Text {
                                anchors.centerIn: parent
                                text: "⚙"
                                color: settingsBtnMouse.containsMouse ? theme.colors.fg : theme.colors.fgMuted
                                font.pixelSize: root.fsBrand
                            }
                            MouseArea {
                                id: settingsBtnMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: settingsDialog.open()
                            }
                            ToolTip.visible: settingsBtnMouse.containsMouse
                            ToolTip.delay: 500
                            ToolTip.text: qsTr("Settings (Ctrl+,)")
                        }
                    }

                    // installed count / filter chip (catalog only)
                    Rectangle {
                        Layout.preferredHeight: 36
                        Layout.preferredWidth: installedText.implicitWidth + 24
                        radius: Math.min(4, theme.radius)
                        color: root.onlyInstalled ? theme.colors.accentSoft
                             : (installedMouse.containsMouse ? theme.colors.cardHover : theme.colors.card)
                        border.width: 1
                        border.color: root.onlyInstalled ? theme.colors.accent
                                     : (installedMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border)
                        visible: root.source === "catalog"
                        Text {
                            id: installedText
                            anchors.centerIn: parent
                            text: qsTr("Installed ") + installed.count
                            color: theme.colors.fg
                            font.pixelSize: root.fsMeta
                        }
                        MouseArea {
                            id: installedMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.onlyInstalled = !root.onlyInstalled
                        }
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: theme.colors.border
                }
            }

            // ---- body ----------------------------------------------------
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // sidebar
                Rectangle {
                    Layout.preferredWidth: 208
                    Layout.fillHeight: true
                    color: theme.colors.bgAlt

                    ListView {
                        id: catList
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 2
                        clip: true
                        model: {
                            var all = [{ value: "", label: qsTr("All"), count: root.activeTotal }];
                            var cs = root.categoryList;
                            for (var i = 0; i < cs.length; ++i)
                                all.push(cs[i]);
                            return all;
                        }
                        delegate: Item {
                            width: catList.width
                            height: Math.max(34, theme.textSize + 22)
                            Rectangle {
                                anchors.fill: parent
                                radius: Math.min(4, theme.radius)
                                color: root.category === modelData.value ? theme.colors.accentSoft : (catMouse.containsMouse ? theme.colors.card : "transparent")
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    spacing: 6
                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.label
                                        color: root.category === modelData.value ? theme.colors.fg : theme.colors.fgMuted
                                        font.pixelSize: root.fsBody
                                        font.bold: root.category === modelData.value
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        visible: modelData.count > 0
                                        text: modelData.count
                                        color: theme.colors.fgDim
                                        font.pixelSize: root.fsSmall
                                    }
                                }
                                MouseArea {
                                    id: catMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        root.category = modelData.value;
                                        if (root.source === "catalog")
                                            root.kind = "";
                                    }
                                }
                            }
                        }

                        ScrollBar.vertical: SlimScrollBar { }
                    }

                    Rectangle {
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        width: 1
                        color: theme.colors.border
                    }
                }

                // centre column: the grid uses the whole width, the detail is
                // an overlay on top of the window (see detailOverlay below)
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 0

                        // kind chips (catalog only)
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: root.source === "catalog" ? 44 : 0
                            visible: root.source === "catalog"
                            color: theme.colors.bg
                            clip: true

                            Row {
                                id: kindRow
                                anchors.left: parent.left
                                anchors.leftMargin: 16
                                anchors.right: parent.right
                                anchors.rightMargin: 16
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 6

                                // 清除当前类型：宽度按文字本身算（以前按 anchors.fill 的
                                // 矩形 implicitWidth 算成 26px，文字就压到旁边的胶囊上了）。
                                Item {
                                    objectName: "clearKind"
                                    height: 30
                                    visible: root.kind.length > 0
                                    width: visible ? clearKindText.implicitWidth + 26 : 0
                                    Rectangle {
                                        anchors.fill: parent
                                        radius: Math.min(4, theme.radius)
                                        color: clearKindMouse.containsMouse ? theme.colors.card : theme.colors.accentSoft
                                        border.width: 1
                                        border.color: theme.colors.accent
                                        Text {
                                            id: clearKindText
                                            anchors.centerIn: parent
                                            text: qsTr("Clear kind ✕")
                                            color: theme.colors.fg
                                            font.pixelSize: root.fsSmall
                                        }
                                        MouseArea {
                                            id: clearKindMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.kind = ""
                                        }
                                    }
                                }
                                Repeater {
                                    model: root.kindChips
                                    Rectangle {
                                        width: chipText.implicitWidth + 20
                                        height: 30
                                        radius: Math.min(4, theme.radius)
                                        color: root.kind === modelData.value ? theme.colors.accentSoft
                                             : (chipMouse.containsMouse ? theme.colors.cardHover : theme.colors.card)
                                        border.width: 1
                                        border.color: root.kind === modelData.value ? theme.colors.accent
                                                     : (chipMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border)
                                        Text {
                                            id: chipText
                                            anchors.centerIn: parent
                                            text: modelData.label + " " + modelData.count
                                            color: root.kind === modelData.value ? theme.colors.fg : theme.colors.fgMuted
                                            font.pixelSize: root.fsSmall
                                        }
                                        MouseArea {
                                            id: chipMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.kind = (root.kind === modelData.value ? "" : modelData.value)
                                        }
                                    }
                                }
                            }
                        }

                        // the grid (full width)
                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true

                            GridView {
                                id: grid
                                objectName: "grid"
                                anchors.fill: parent
                                anchors.margins: 10
                                clip: true
                                cacheBuffer: 400
                                model: root.activeModel
                                interactive: true
                                keyNavigationEnabled: true
                                activeFocusOnTab: true
                                cellWidth: Math.max(230, Math.floor((width - 8) / Math.max(2, Math.floor((width + 8) / 272))))
                                // the text block below the thumbnail grows with the desktop text size
                                cellHeight: Math.round(cellWidth * 0.54) + Math.round(theme.textSize * 6.7) + 33

                                ScrollBar.vertical: SlimScrollBar { }

                                onCountChanged: {
                                    if (count > 0 && currentIndex < 0)
                                        currentIndex = 0;
                                    else if (currentIndex >= count)
                                        currentIndex = count - 1;
                                }
                                onCurrentIndexChanged: {
                                    if (currentIndex >= 0 && currentIndex < count)
                                        positionViewAtIndex(currentIndex, GridView.Contain);
                                }

                                Keys.onPressed: function(event) {
                                    var n = grid.count;
                                    if (n <= 0)
                                        return;
                                    var cur = grid.currentIndex < 0 ? 0 : grid.currentIndex;
                                    var cols = Math.max(1, Math.floor(grid.width / grid.cellWidth));
                                    var rows = Math.max(1, Math.floor(grid.height / grid.cellHeight));
                                    if (event.key === Qt.Key_Home) {
                                        root.moveGridCursor(0);
                                        event.accepted = true;
                                    } else if (event.key === Qt.Key_End) {
                                        root.moveGridCursor(n - 1);
                                        event.accepted = true;
                                    } else if (event.key === Qt.Key_PageDown) {
                                        root.moveGridCursor(cur + cols * rows);
                                        event.accepted = true;
                                    } else if (event.key === Qt.Key_PageUp) {
                                        root.moveGridCursor(cur - cols * rows);
                                        event.accepted = true;
                                    }
                                }
                                Keys.onReturnPressed: function(event) {
                                    root.openCurrent();
                                    event.accepted = true;
                                }
                                Keys.onEnterPressed: function(event) {
                                    root.openCurrent();
                                    event.accepted = true;
                                }
                                Keys.onSpacePressed: function(event) {
                                    root.openCurrent();
                                    event.accepted = true;
                                }
                                Keys.onEscapePressed: function(event) {
                                    if (root.detailOpen)
                                        root.closeDetail();
                                    event.accepted = true;
                                }

                                delegate: Item {
                                    width: grid.cellWidth
                                    height: grid.cellHeight

                                    Card {
                                        anchors.fill: parent
                                        anchors.margins: 6
                                        title: model.name
                                        subtitle: model.summary
                                        author: model.author
                                        kindLabel: model.kind
                                        installed: model.installed
                                        installable: model.installable
                                        thumbnail: model.thumbnail
                                        initials: model.initials
                                        stars: model.stars
                                        downloads: model.downloads
                                        rating: model.rating
                                        selected: grid.currentIndex === index
                                        opened: root.detailRow === index && root.detailOpen
                                        busy: installer.busy && installer.busyId === model.id
                                        onActivated: root.activateCard(index)
                                    }
                                }

                                footer: Item {
                                    width: grid.width
                                    height: root.source === "registry" && registry.more ? 60 : 0
                                    visible: height > 0

                                    Rectangle {
                                        anchors.centerIn: parent
                                        width: 160
                                        height: 36
                                        radius: theme.radius
                                        color: moreMouse.containsMouse ? theme.colors.accentHover : theme.colors.accent
                                        Text {
                                            anchors.centerIn: parent
                                            text: registry.loading ? qsTr("Loading…") : qsTr("Load more")
                                            color: theme.colors.accentText
                                            font.pixelSize: root.fsBody
                                            font.bold: true
                                        }
                                        MouseArea {
                                            id: moreMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: registry.loadMore()
                                        }
                                    }
                                }
                            }

                            // empty / loading / error state
                            Item {
                                anchors.fill: parent
                                visible: root.activeCount === 0

                                Column {
                                    anchors.centerIn: parent
                                    spacing: 12
                                    width: Math.min(480, parent.width - 48)

                                    Spinner {
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        visible: root.activeLoading
                                        running: root.activeLoading
                                        glyphSize: root.fsTitle
                                        color: theme.colors.fgMuted
                                    }
                                    Text {
                                        width: parent.width
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.Wrap
                                        text: root.activeLoading ? qsTr("Loading…")
                                              : (root.activeError.length > 0 ? root.activeError
                                              : (root.hasActiveFilters ? qsTr("No matching results") : qsTr("Nothing here yet")))
                                        color: (root.activeError.length > 0 && !root.activeLoading) ? theme.colors.danger : theme.colors.fgMuted
                                        font.pixelSize: root.fsCard
                                    }
                                    Rectangle {
                                        objectName: "clearFiltersBtn"
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        visible: !root.activeLoading && root.activeError.length === 0 && root.hasActiveFilters
                                        width: clearFilterText.implicitWidth + 34
                                        height: 34
                                        radius: theme.radius
                                        color: clearFilterMouse.containsMouse ? theme.colors.accentHover : theme.colors.accent
                                        Text {
                                            id: clearFilterText
                                            anchors.centerIn: parent
                                            text: qsTr("Clear filters")
                                            color: theme.colors.accentText
                                            font.pixelSize: root.fsBody
                                            font.bold: true
                                        }
                                        MouseArea {
                                            id: clearFilterMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.clearFilters()
                                        }
                                    }
                                    Rectangle {
                                        objectName: "retryBtn"
                                        anchors.horizontalCenter: parent.horizontalCenter
                                        visible: !root.activeLoading && root.activeError.length > 0
                                        width: 120
                                        height: 34
                                        radius: theme.radius
                                        color: retryMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                                        border.width: 1
                                        border.color: retryMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border
                                        Text {
                                            anchors.centerIn: parent
                                            text: qsTr("Retry")
                                            color: theme.colors.fg
                                            font.pixelSize: root.fsBody
                                        }
                                        MouseArea {
                                            id: retryMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.refresh()
                                        }
                                    }
                                }
                            }
                        }

                        // status bar
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 30
                            color: theme.colors.bgAlt

                            Rectangle {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                height: 1
                                color: theme.colors.border
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 16
                                anchors.rightMargin: 16
                                spacing: 12

                                Text {
                                    text: qsTr("Showing %1 of %2 plugins").arg(root.activeCount).arg(root.activeTotal)
                                    color: theme.colors.fgDim
                                    font.pixelSize: root.fsStatus
                                }
                                RowLayout {
                                    visible: root.activeLoading
                                    spacing: 5
                                    Spinner {
                                        running: root.activeLoading
                                        glyphSize: root.fsStatus
                                        color: theme.colors.fgDim
                                    }
                                    Text {
                                        text: qsTr("Loading…")
                                        color: theme.colors.fgDim
                                        font.pixelSize: root.fsStatus
                                    }
                                }
                                Item { Layout.fillWidth: true }
                                RowLayout {
                                    visible: installer.busy
                                    spacing: 6
                                    Spinner {
                                        running: installer.busy
                                        glyphSize: root.fsMeta
                                        color: theme.colors.accent
                                    }
                                    Text {
                                        text: installer.busyKind === "install" ? qsTr("Installing ") + installer.busyId
                                            : (installer.busyKind === "remove" ? qsTr("Removing ") + installer.busyId
                                            : qsTr("Updating ") + installer.busyId)
                                        color: theme.colors.accent
                                        font.pixelSize: root.fsStatus
                                        font.bold: true
                                    }
                                }
                                Text {
                                    visible: root.source === "registry" && registry.baseUrl.length > 0
                                    text: qsTr("Registry: ") + registry.baseUrl.replace("https://", "")
                                    color: theme.colors.fgDim
                                    font.pixelSize: root.fsStatus
                                }
                                Text {
                                    visible: root.source === "catalog" && catalog.updatedText.length > 0
                                    text: qsTr("Catalog updated ") + catalog.updatedText
                                    color: theme.colors.fgDim
                                    font.pixelSize: root.fsStatus
                                }
                            }
                        }
                    }
                }
            }
        }

        // ------------------------------------------------- floating detail card
        // The detail is an overlay (dim scrim + centred card) instead of a
        // side pane, so the grid keeps the full width while the card is closed.
        // It sits below the toast and the shortcut sheet.
        Item {
            id: detailOverlay
            objectName: "detailOverlay"
            anchors.fill: parent
            z: 90
            visible: root.detailOpen || holding
            opacity: 0

            // Kept true while the overlay fades out after the detail was closed
            // (set by close(), cleared when the fade-out has finished).
            property bool holding: false

            // Open: fade in and let the card settle from a slightly smaller
            // scale. Close: fade out, then hide. The animators run on the
            // scene graph, so no frame of the transition goes through the GUI
            // thread.
            function open() {
                holding = false;
                closeAnim.stop();
                cardCloseAnim.stop();
                openAnim.restart();
                cardOpenAnim.restart();
            }
            function close() {
                if (!visible)
                    return;
                holding = true;
                openAnim.stop();
                cardOpenAnim.stop();
                closeAnim.restart();
                cardCloseAnim.restart();
            }

            OpacityAnimator {
                id: openAnim
                target: detailOverlay
                from: 0
                to: 1
                duration: 150
                easing.type: Easing.OutCubic
            }
            OpacityAnimator {
                id: closeAnim
                target: detailOverlay
                from: 1
                to: 0
                duration: 130
                easing.type: Easing.OutCubic
                onFinished: {
                    if (!root.detailOpen)
                        detailOverlay.holding = false;
                }
            }
            ScaleAnimator {
                id: cardOpenAnim
                target: detailCard
                from: 0.96
                to: 1
                duration: 170
                easing.type: Easing.OutCubic
            }
            ScaleAnimator {
                id: cardCloseAnim
                target: detailCard
                from: 1
                to: 0.97
                duration: 130
                easing.type: Easing.OutCubic
            }

            // dim scrim; a click on it closes the card and the wheel stays out
            // of the grid behind it
            Rectangle {
                id: scrim
                objectName: "detailScrim"
                anchors.fill: parent
                color: "#000000"
                opacity: theme.light ? 0.30 : 0.55

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.closeDetail()
                    onWheel: function(wheel) { wheel.accepted = true }
                }
            }

            // the floating card: at most 760 px wide and never larger than the
            // window minus margins; as tall as its content while that fits,
            // scrolling once it does not
            Rectangle {
                id: detailCard
                objectName: "detailCard"
                anchors.centerIn: parent
                width: Math.min(760, detailOverlay.width - 48)
                height: Math.max(200, Math.min(Math.ceil(detailPane.contentHeight), detailOverlay.height - 56))
                radius: theme.radius
                color: theme.colors.bgAlt
                border.width: 1
                border.color: theme.colors.borderStrong
                clip: true
                scale: 0.96

                // a click or wheel on the card itself stops here: the scrim
                // behind must not close the card and the grid must not scroll
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onWheel: function(wheel) { wheel.accepted = true }
                }

                DetailPane {
                    id: detailPane
                    objectName: "detailPane"
                    anchors.fill: parent
                    detail: root.detail
                    logText: installer.log
                    busy: installer.busy
                    busyKind: installer.busyKind
                    busyId: installer.busyId
                    omarchyAvailable: installer.omarchyAvailable
                    baseUrl: registry.baseUrl
                    onInstallRequested: root.doInstall()
                    onRemoveRequested: root.doRemove()
                    onUpdateRequested: root.doUpdate()
                    onCloseRequested: root.closeDetail()
                }
            }
        }

        // toast
        Rectangle {
            z: 100
            visible: root.toast.length > 0
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 52
            width: toastText.implicitWidth + 32
            height: 38
            radius: theme.radius
            color: theme.colors.cardHover
            border.width: 1
            border.color: theme.colors.borderStrong
            opacity: visible ? 1 : 0

            Text {
                id: toastText
                anchors.centerIn: parent
                text: root.toast
                color: theme.colors.fg
                font.pixelSize: root.fsBody
            }

            Behavior on opacity { OpacityAnimator { duration: 150 } }
        }

        // -------------------------------------------------- shortcut cheatsheet (?)
        // A plain overlay rather than a Popup: a focused popup swallows window
        // shortcuts, and the "?" key has to toggle the sheet closed again.
        Item {
            id: help
            objectName: "help"
            property bool opened: false
            visible: opened
            anchors.fill: parent
            z: 300

            function open() {
                opened = true;
                forceActiveFocus();
            }
            function close() {
                opened = false;
                var back = root.helpReturnFocus;
                root.helpReturnFocus = null;
                if (back && back.visible)
                    back.forceActiveFocus();
                else
                    root.focusGrid();
            }

            Keys.onPressed: function(event) {
                if (event.key === Qt.Key_Escape) {
                    help.close();
                    event.accepted = true;
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
                    event.accepted = true;
                }
            }

            // scrim; a click on it closes the sheet
            Rectangle {
                anchors.fill: parent
                color: theme.colors.bg
                opacity: 0.72
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: help.close()
                }
            }

            Rectangle {
                anchors.centerIn: parent
                width: helpColumn.implicitWidth + 48
                height: helpColumn.implicitHeight + 48
                radius: theme.radius
                color: theme.colors.bgAlt
                border.width: 1
                border.color: theme.colors.borderStrong

                MouseArea { anchors.fill: parent }

                ColumnLayout {
                    id: helpColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 24
                    spacing: 8

                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Keyboard shortcuts")
                        color: theme.colors.fg
                        font.pixelSize: root.fsBrand
                        font.bold: true
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: theme.colors.border
                    }
                    Repeater {
                        model: root.shortcutList
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 20

                            Text {
                                Layout.preferredWidth: 170
                                text: modelData.keys
                                color: theme.colors.accent
                                font.pixelSize: root.fsSmall
                                font.bold: true
                            }
                            Text {
                                Layout.fillWidth: true
                                text: modelData.action
                                color: theme.colors.fg
                                font.pixelSize: root.fsSmall
                            }
                        }
                    }
                    Text {
                        Layout.topMargin: 4
                        Layout.fillWidth: true
                        text: qsTr("Press ? or Esc to close")
                        color: theme.colors.fgDim
                        font.pixelSize: root.fsSmall
                    }
                }
            }
        }

        // Settings / Updates overlays sit on top of the floating card and toast.
        SettingsDialog {
            id: settingsDialog
            objectName: "settingsDialog"
            anchors.fill: parent
            z: 400
        }
        UpdatesDialog {
            id: updatesDialog
            objectName: "updatesDialog"
            anchors.fill: parent
            z: 400
        }
    }

    Component.onCompleted: {
        if (query.length > 0) {
            catalog.search = query;
            registry.search = query;
        }
        if ((appOptions.kind || "").length > 0)
            root.kind = appOptions.kind;
        if ((appOptions.category || "").length > 0)
            root.category = appOptions.category;
        // The catalog is the default source: load it unless something is cached.
        if (source === "catalog" && catalog.total === 0)
            catalog.reload();
        if (source === "registry" && registry.count === 0)
            registry.reload();
        for (var i = 0; i < sortOptions.length; ++i) {
            if (sortOptions[i][0] === sortKey) {
                sortBox.currentIndex = i;
                break;
            }
        }
        // Focus rule: the search field owns the keyboard after startup.
        searchInput.forceActiveFocus();
        // QA hook (offscreen screenshots): --dialog settings|updates opens a dialog.
        if (appOptions.dialog === "settings")
            settingsDialog.open();
        else if (appOptions.dialog === "updates")
            updatesDialog.open();
    }
}
