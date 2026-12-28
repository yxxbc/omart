import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: root
    visible: true
    width: 1400
    height: 900
    minimumWidth: 1040
    minimumHeight: 660
    title: qsTr("Omarchy 插件商店")
    color: theme.colors.bg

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

    readonly property var activeModel: source === "registry" ? registry : catalog
    readonly property int activeCount: source === "registry" ? registry.count : catalog.count
    readonly property int activeTotal: source === "registry" ? registry.total : catalog.total
    readonly property bool activeLoading: source === "registry" ? registry.loading : catalog.loading
    readonly property string activeError: source === "registry" ? registry.error : catalog.error

    readonly property var sortOptions: source === "registry"
        ? [["downloads", "下载量"], ["trending", "趋势"], ["rating", "评分"], ["updated", "最近更新"], ["newest", "最新发布"], ["name", "名称"]]
        : [["relevance", "相关度"], ["stars", "星标"], ["newest", "最新收录"], ["updated", "最近更新"], ["name", "名称"]]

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

    // ---------------------------------------------------------------- logic
    function setSource(s) {
        if (source === s)
            return;
        source = s;
        category = "";
        kind = "";
        sortKey = s === "registry" ? "downloads" : "relevance";
        detail = ({});
        detailRow = -1;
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

    function openRow(row, modelObj) {
        detailRow = row;
        detail = modelObj.get(row);
        if (source === "registry" && detail.publisher && detail.name)
            registry.requestDetail(detail.publisher, detail.name);
    }

    function refreshDetail() {
        if (detailRow < 0 || !detail.id)
            return;
        var base = activeModel.get(detailRow);
        if (!base || base.id !== detail.id)
            return;
        detail = Object.assign({}, detail, base);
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
            root.showToast(ok ? (qsTr("完成: ") + id) : (qsTr("失败: ") + message));
            root.refreshDetail();
        }
    }

    Connections {
        target: catalog
        function onCountChanged() {
            if (!root.autoOpened && appOptions.row >= 0 && catalog.count > 0 && root.source === "catalog") {
                root.autoOpened = true;
                root.openRow(Math.min(appOptions.row, catalog.count - 1), catalog);
            }
        }
    }

    Connections {
        target: registry
        function onCountChanged() {
            if (!root.autoOpened && appOptions.row >= 0 && registry.count > 0 && root.source === "registry") {
                root.autoOpened = true;
                root.openRow(Math.min(appOptions.row, registry.count - 1), registry);
            }
        }
    }

    // ---------------------------------------------------------------- layout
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
                        font.pixelSize: 16
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Text {
                        text: qsTr("Omarchy 插件商店")
                        color: theme.colors.fg
                        font.pixelSize: 16
                        font.bold: true
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }

                // source switch
                Rectangle {
                    Layout.preferredHeight: 36
                    width: sourceRow.implicitWidth + 6
                    radius: 10
                    color: theme.colors.card
                    border.width: 1
                    border.color: theme.colors.border

                    Row {
                        id: sourceRow
                        anchors.centerIn: parent
                        spacing: 2
                        Repeater {
                            model: [["catalog", qsTr("社区目录")], ["registry", qsTr("官方注册表")]]
                            Rectangle {
                                width: tabText.implicitWidth + 22
                                height: 28
                                radius: 8
                                color: root.source === modelData[0] ? theme.colors.accent : "transparent"
                                Text {
                                    id: tabText
                                    anchors.centerIn: parent
                                    text: modelData[1]
                                    color: root.source === modelData[0] ? theme.colors.accentText : theme.colors.fgMuted
                                    font.pixelSize: 12
                                    font.bold: root.source === modelData[0]
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.setSource(modelData[0])
                                }
                            }
                        }
                    }
                }

                // search
                Rectangle {
                    Layout.preferredWidth: 340
                    Layout.preferredHeight: 36
                    radius: 10
                    color: theme.colors.card
                    border.width: 1
                    border.color: searchInput.activeFocus ? theme.colors.accent : theme.colors.border

                    TextInput {
                        id: searchInput
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 30
                        verticalAlignment: TextInput.AlignVCenter
                        color: theme.colors.fg
                        selectionColor: theme.colors.accent
                        selectedTextColor: theme.colors.accentText
                        font.pixelSize: 13
                        text: root.query
                        onTextEdited: root.query = text
                        Keys.onEscapePressed: root.query = ""
                    }
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        visible: searchInput.text.length === 0
                        text: qsTr("搜索插件、作者、标签…")
                        color: theme.colors.fgDim
                        font.pixelSize: 13
                    }
                    Text {
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        visible: searchInput.text.length > 0
                        text: "✕"
                        color: theme.colors.fgMuted
                        font.pixelSize: 12
                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -6
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.query = ""
                        }
                    }
                }

                Item { Layout.fillWidth: true }

                // sort
                ComboBox {
                    id: sortBox
                    Layout.preferredWidth: 128
                    Layout.preferredHeight: 36
                    model: root.sortOptions.map(function(o) { return o[1] })
                    onActivated: function(index) { root.sortKey = root.sortOptions[index][0] }

                    background: Rectangle {
                        radius: 10
                        color: theme.colors.card
                        border.width: 1
                        border.color: theme.colors.border
                    }
                    contentItem: Text {
                        leftPadding: 12
                        rightPadding: 12
                        text: sortBox.displayText + "  ▾"
                        color: theme.colors.fg
                        font.pixelSize: 13
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                    delegate: ItemDelegate {
                        width: sortBox.width
                        contentItem: Text {
                            text: modelData
                            color: theme.colors.fg
                            font.pixelSize: 13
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
                    radius: 10
                    color: refreshMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                    border.width: 1
                    border.color: theme.colors.border
                    Text {
                        anchors.centerIn: parent
                        text: "⟳"
                        color: theme.colors.fg
                        font.pixelSize: 16
                    }
                    MouseArea {
                        id: refreshMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.refresh()
                    }
                }

                // installed count
                Rectangle {
                    Layout.preferredHeight: 36
                    width: installedText.implicitWidth + 24
                    radius: 10
                    color: root.onlyInstalled ? theme.colors.accentSoft : theme.colors.card
                    border.width: 1
                    border.color: root.onlyInstalled ? theme.colors.accent : theme.colors.border
                    visible: root.source === "catalog"
                    Text {
                        id: installedText
                        anchors.centerIn: parent
                        text: qsTr("已安装 ") + installed.count
                        color: theme.colors.fg
                        font.pixelSize: 12
                    }
                    MouseArea {
                        anchors.fill: parent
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
                        var all = [{ value: "", label: qsTr("全部"), count: root.activeTotal }];
                        var cs = root.categoryList;
                        for (var i = 0; i < cs.length; ++i)
                            all.push(cs[i]);
                        return all;
                    }
                    delegate: Item {
                        width: catList.width
                        height: 34
                        Rectangle {
                            anchors.fill: parent
                            radius: 8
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
                                    font.pixelSize: 13
                                    font.bold: root.category === modelData.value
                                    elide: Text.ElideRight
                                }
                                Text {
                                    visible: modelData.count > 0
                                    text: modelData.count
                                    color: theme.colors.fgDim
                                    font.pixelSize: 11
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

                    ScrollBar.vertical: ScrollBar { }
                }

                Rectangle {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 1
                    color: theme.colors.border
                }
            }

            // centre column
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

                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: 16
                            anchors.rightMargin: 16
                            spacing: 6
                            anchors.verticalCenter: parent.verticalCenter
                            Item {
                                height: 30
                                visible: root.kind.length > 0
                                width: kindChipItem.implicitWidth + 26
                                Rectangle {
                                    id: kindChipItem
                                    anchors.fill: parent
                                    radius: 8
                                    color: theme.colors.accentSoft
                                    border.width: 1
                                    border.color: theme.colors.accent
                                    Text {
                                        anchors.centerIn: parent
                                        text: qsTr("清除类型 ✕ ")
                                        color: theme.colors.fg
                                        font.pixelSize: 11
                                    }
                                    MouseArea {
                                        anchors.fill: parent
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
                                    radius: 8
                                    color: root.kind === modelData.value ? theme.colors.accentSoft : theme.colors.card
                                    border.width: 1
                                    border.color: root.kind === modelData.value ? theme.colors.accent : theme.colors.border
                                    Text {
                                        id: chipText
                                        anchors.centerIn: parent
                                        text: modelData.label + " " + modelData.count
                                        color: root.kind === modelData.value ? theme.colors.fg : theme.colors.fgMuted
                                        font.pixelSize: 11
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: root.kind = (root.kind === modelData.value ? "" : modelData.value)
                                    }
                                }
                            }
                        }
                    }

                    // grid + detail
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 0

                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true

                            GridView {
                                id: grid
                                anchors.fill: parent
                                anchors.margins: 10
                                clip: true
                                cacheBuffer: 400
                                model: root.activeModel
                                cellWidth: Math.max(230, Math.floor((width - 8) / Math.max(2, Math.floor((width + 8) / 272))))
                                cellHeight: Math.round(cellWidth * 0.54) + 108

                                ScrollBar.vertical: ScrollBar { }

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
                                        selected: root.detailRow === index && (root.detail.id || "").length > 0
                                        onActivated: root.openRow(index, root.activeModel)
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
                                        radius: 10
                                        color: moreMouse.containsMouse ? theme.colors.accentHover : theme.colors.accent
                                        Text {
                                            anchors.centerIn: parent
                                            text: registry.loading ? qsTr("加载中…") : qsTr("加载更多")
                                            color: theme.colors.accentText
                                            font.pixelSize: 13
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
                            Column {
                                anchors.centerIn: parent
                                spacing: 8
                                visible: root.activeCount === 0

                                Text {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    text: root.activeLoading ? qsTr("加载中…")
                                          : (root.activeError.length > 0 ? root.activeError
                                          : (root.query.length > 0 ? qsTr("没有匹配的结果") : qsTr("这里还没有内容")))
                                    color: root.activeError.length > 0 ? theme.colors.danger : theme.colors.fgMuted
                                    font.pixelSize: 14
                                    width: Math.min(480, root.width - 320)
                                    horizontalAlignment: Text.AlignHCenter
                                    wrapMode: Text.Wrap
                                }
                                Rectangle {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    visible: !root.activeLoading && root.activeError.length > 0
                                    width: 120
                                    height: 34
                                    radius: 10
                                    color: theme.colors.card
                                    border.width: 1
                                    border.color: theme.colors.border
                                    Text {
                                        anchors.centerIn: parent
                                        text: qsTr("重试")
                                        color: theme.colors.fg
                                        font.pixelSize: 13
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: root.refresh()
                                    }
                                }
                            }
                        }

                        // detail pane
                        Rectangle {
                            Layout.preferredWidth: 430
                            Layout.fillHeight: true
                            visible: root.detailRow >= 0 && (root.detail.id || "").length > 0
                            color: theme.colors.bgAlt
                            border.width: 1
                            border.color: theme.colors.border

                            DetailPane {
                                anchors.fill: parent
                                detail: root.detail
                                logText: installer.log
                                busy: installer.busy
                                busyKind: installer.busyKind
                                omarchyAvailable: installer.omarchyAvailable
                                baseUrl: registry.baseUrl
                                onInstallRequested: root.doInstall()
                                onRemoveRequested: root.doRemove()
                                onUpdateRequested: root.doUpdate()
                                onCloseRequested: {
                                    root.detailRow = -1;
                                    root.detail = ({});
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
                                text: qsTr("显示 %1 / 共 %2 个插件").arg(root.activeCount).arg(root.activeTotal)
                                color: theme.colors.fgDim
                                font.pixelSize: 11
                            }
                            Text {
                                visible: root.activeLoading
                                text: qsTr("加载中…")
                                color: theme.colors.fgDim
                                font.pixelSize: 11
                            }
                            Item { Layout.fillWidth: true }
                            Text {
                                visible: root.source === "registry" && registry.baseUrl.length > 0
                                text: qsTr("注册表: ") + registry.baseUrl.replace("https://", "")
                                color: theme.colors.fgDim
                                font.pixelSize: 11
                            }
                            Text {
                                visible: root.source === "catalog" && catalog.updatedText.length > 0
                                text: qsTr("目录更新于 ") + catalog.updatedText
                                color: theme.colors.fgDim
                                font.pixelSize: 11
                            }
                            Text {
                                visible: installer.busy
                                text: installer.busyKind === "install" ? qsTr("正在安装 ") + installer.busyId
                                    : (installer.busyKind === "remove" ? qsTr("正在卸载 ") + installer.busyId
                                    : qsTr("正在更新 ") + installer.busyId)
                                color: theme.colors.accent
                                font.pixelSize: 11
                            }
                        }
                    }
                }
            }
        }
    }

    // toast
    Rectangle {
        visible: root.toast.length > 0
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 52
        width: toastText.implicitWidth + 32
        height: 38
        radius: 12
        color: theme.colors.cardHover
        border.width: 1
        border.color: theme.colors.borderStrong
        opacity: visible ? 1 : 0

        Text {
            id: toastText
            anchors.centerIn: parent
            text: root.toast
            color: theme.colors.fg
            font.pixelSize: 13
        }

        Behavior on opacity { NumberAnimation { duration: 150 } }
    }

    Component.onCompleted: {
        if (query.length > 0) {
            catalog.search = query;
            registry.search = query;
        }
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
    }
}
