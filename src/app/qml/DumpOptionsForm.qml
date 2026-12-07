pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Quarry.Controls

// The options form of the dump and restore dialog: the file, the tables, the format and the
// restore phrase. Split from DumpDialog.qml; `dialog` is the dialog it belongs to.
Flickable {
    id: flick

    // The DumpDialog this part belongs to.
    required property QDialog dialog

    readonly property alias browseBtn: browseBtn
    readonly property alias clearBtn: clearBtn
    readonly property alias contentCombo: contentCombo
    readonly property alias flick: flick
    readonly property alias formatCombo: formatCombo
    readonly property alias nameInput: nameInput
    readonly property alias ownershipBox: ownershipBox
    readonly property alias passwordBtn: passwordBtn
    readonly property alias pathField: pathField
    readonly property alias phraseInput: phraseInput
    readonly property alias refsBox: refsBox
    readonly property alias schemasField: schemasField
    readonly property alias searchField: searchField
    readonly property alias selectAllBtn: selectAllBtn
    readonly property alias shownTimer: shownTimer
    readonly property alias tableList: tableList
    readonly property alias tablesBox: tablesBox

    Layout.fillWidth: true
    Layout.preferredWidth: Theme.controlHeight * 24 + formBar.width
    Layout.preferredHeight: Math.min(form.implicitHeight, Math.max(Theme.controlHeight * 6, (dialog.parent ? dialog.parent.height : 600) - Theme.controlHeight * 8))
    visible: dialog.formShown
    contentWidth: width
    contentHeight: form.implicitHeight
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    // The track is always there, so the form keeps its width whether it scrolls or not.
    T.ScrollBar.vertical: QScrollBar {
        id: formBar
    }

    ColumnLayout {
        id: form

        width: flick.width - formBar.width
        spacing: Theme.spacing * 2

        Text {
            id: intro

            Layout.fillWidth: true
            text: dialog.isDump ? qsTr("Dump “%1” (%2, connection %3) to a file.").arg(dialog.info.database ?? "").arg(dialog.info.engine ?? "").arg(dialog.info.name ?? "") : qsTr("Restore a file into “%1” (%2, connection %3).").arg(dialog.info.database ?? "").arg(dialog.info.engine ?? "").arg(dialog.info.name ?? "")
            font.pointSize: Theme.fontSize
            color: Theme.fgDefault
            wrapMode: Text.WordWrap

            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        // Not available for this connection: the reason, and nothing else to fill in.
        RowLayout {
            Layout.fillWidth: true
            visible: dialog.info.supported !== true
            spacing: Theme.spacing

            Icon {
                Layout.alignment: Qt.AlignTop
                text: Icons.circleAlert
                color: Theme.danger
            }

            Text {
                Layout.fillWidth: true
                text: dialog.info.reason ?? ""
                font.pointSize: Theme.fontSize
                font.bold: true
                color: Theme.danger
                wrapMode: Text.WordWrap

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
        }

        // "Ask every time" and the password is not in memory yet: say so, and ask for it.
        RowLayout {
            id: passwordNotice

            Layout.fillWidth: true
            visible: dialog.info.supported === true && dialog.info.needsPassword === true
            spacing: Theme.spacing

            Icon {
                Layout.alignment: Qt.AlignTop
                text: Icons.circleAlert
                color: Theme.danger
            }

            Text {
                Layout.fillWidth: true
                text: qsTr("This connection asks for its password every time. Enter it to continue.")
                font.pointSize: Theme.fontSize
                font.bold: true
                color: Theme.danger
                wrapMode: Text.WordWrap

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            QButton {
                id: passwordBtn

                text: qsTr("Enter password…")
                onClicked: dialog.controller.requestPassword(dialog.connectionId)
            }
        }

        // ---- dump options ----

        GridLayout {
            Layout.fillWidth: true
            visible: dialog.isDump && dialog.info.supported === true
            columns: 2
            columnSpacing: Theme.spacing * 3
            rowSpacing: Theme.spacing * 2

            Text {
                id: contentLabel

                text: qsTr("Contents")
                font.pointSize: Theme.fontSize
                color: Theme.fgDefault
            }

            QComboBox {
                id: contentCombo

                Layout.fillWidth: true
                accessibleName: contentLabel.text
                model: [qsTr("Structure and data"), qsTr("Structure only"), qsTr("Data only")]
            }

            Text {
                id: formatLabel

                visible: dialog.isPostgres
                text: qsTr("Format")
                font.pointSize: Theme.fontSize
                color: Theme.fgDefault
            }

            QComboBox {
                id: formatCombo

                Layout.fillWidth: true
                visible: dialog.isPostgres
                accessibleName: formatLabel.text
                model: [qsTr("Plain SQL script (.sql)"), qsTr("Custom archive (.dump, restored with pg_restore)")]
                onCurrentIndexChanged: {
                    if (pathField.text !== "") {
                        const before = pathField.text;
                        pathField.text = dialog.controller.retarget(before, currentIndex === 1);
                        if (dialog.opened && pathField.text !== before)
                            dialog.announce(qsTr("File changed to %1").arg(pathField.text), false);
                    }
                }
            }

            Text {
                id: schemasLabel

                visible: dialog.isPostgres
                text: qsTr("Schemas")
                font.pointSize: Theme.fontSize
                color: Theme.fgDefault
            }

            QTextField {
                id: schemasField

                Layout.fillWidth: true
                visible: dialog.isPostgres
                accessibleName: schemasLabel.text
                placeholderText: qsTr("All schemas (or names separated by commas)")
            }

            Text {
                visible: dialog.isPostgres
                text: qsTr("Owners and privileges")
                font.pointSize: Theme.fontSize
                color: Theme.fgDefault
            }

            QCheckBox {
                id: ownershipBox

                visible: dialog.isPostgres
                text: qsTr("Include owners and privileges (GRANT, OWNER TO)")
            }
        }

        // ---- the table selector ----

        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.isDump && dialog.info.supported === true
            spacing: Theme.spacing

            QCheckBox {
                id: tablesBox

                enabled: dialog.tablesReady
                text: qsTr("Choose the tables to dump")
                Accessible.description: dialog.tablesReady ? "" : tablesNote.text
            }

            // Why the selector is off, or what it holds.
            Text {
                id: tablesNote

                Layout.fillWidth: true
                visible: text !== ""
                text: {
                    const s = dialog.controller.tablesState;
                    if (s === "loading")
                        return qsTr("Loading the tables… The whole database is dumped unless you choose some.");
                    if (s === "failed")
                        return qsTr("The tables could not be listed: %1 The whole database is dumped.").arg(dialog.controller.tablesError);
                    if (s === "unavailable")
                        return dialog.info.canPickTables === true ? qsTr("Connect to the database first to choose tables. The whole database is dumped.") : qsTr("Choosing tables is not possible for this database. The whole database is dumped.");
                    if (s === "ready" && dialog.controller.tablesTruncated)
                        return qsTr("Showing the first %1 tables.").arg(dialog.controller.tables.length);
                    if (s === "ready" && dialog.controller.tables.length === 0)
                        return qsTr("This database has no tables.");
                    return "";
                }
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WordWrap

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: dialog.chooseTables
                spacing: Theme.spacing

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacing

                    QTextField {
                        id: searchField

                        Layout.fillWidth: true
                        accessibleName: qsTr("Search tables")
                        placeholderText: qsTr("Search tables")
                        onTextChanged: if (dialog.opened && dialog.formShown && dialog.chooseTables)
                            shownTimer.restart()
                    }

                    // Debounced so a screen reader does not read out every keystroke.
                    Timer {
                        id: shownTimer

                        interval: 600
                        onTriggered: if (dialog.opened && dialog.formShown && dialog.chooseTables)
                            dialog.announce(qsTr("%n table(s) shown", "", dialog.visibleRows.length), false)
                    }

                    QButton {
                        id: selectAllBtn

                        text: qsTr("Select shown")
                        onClicked: dialog.setAll(true)
                    }

                    QButton {
                        id: clearBtn

                        text: qsTr("Clear shown")
                        onClicked: dialog.setAll(false)
                    }
                }

                // One tab stop: Up/Down move, Space ticks. Tables that come along by a
                // foreign key say so in words, not only in color.
                ListView {
                    id: tableList

                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(contentHeight, Theme.controlHeight * 7)
                    clip: true
                    model: dialog.visibleRows
                    activeFocusOnTab: true
                    focusPolicy: Qt.StrongFocus
                    keyNavigationEnabled: true
                    boundsBehavior: Flickable.StopAtBounds
                    T.ScrollBar.vertical: QScrollBar {
                        id: tableBar
                    }
                    Keys.onSpacePressed: {
                        if (currentIndex >= 0)
                            dialog.toggleRow(dialog.visibleRows[currentIndex]);
                    }

                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Tables")
                    Accessible.focusable: true

                    delegate: Rectangle {
                        id: tableRow

                        required property int modelData
                        required property int index
                        readonly property bool ticked: dialog.selection[modelData] === true
                        readonly property bool pulled: !ticked && dialog.effectiveRows.includes(modelData)

                        width: Math.max(0, tableList.width - tableBar.width)
                        height: Theme.controlHeight
                        color: ListView.isCurrentItem && tableList.activeFocus ? Theme.selectionBg : Qt.alpha(Theme.bgRaised, 0)

                        Accessible.role: Accessible.CheckBox
                        Accessible.name: (dialog.controller.tables[modelData]?.label ?? "") + (pulled ? ", " + qsTr("included because a selected table references it") : "")
                        Accessible.checkable: true
                        Accessible.checked: ticked || pulled
                        Accessible.onToggleAction: dialog.toggleRow(modelData)

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacing * 2
                            anchors.rightMargin: Theme.spacing * 2
                            spacing: Theme.spacing * 2

                            Icon {
                                text: tableRow.ticked || tableRow.pulled ? Icons.check : ""
                                color: tableRow.ListView.isCurrentItem && tableList.activeFocus ? Theme.selectionFg : Theme.fgDefault
                                opacity: tableRow.ticked ? 1 : 0.6
                            }

                            Text {
                                Layout.fillWidth: true
                                text: (dialog.controller.tables[tableRow.modelData]?.label ?? "")
                                font.pointSize: Theme.fontSize
                                font.bold: tableRow.ticked
                                color: tableRow.ListView.isCurrentItem && tableList.activeFocus ? Theme.selectionFg : Theme.fgDefault
                                elide: Text.ElideRight
                            }

                            Text {
                                visible: tableRow.pulled
                                text: qsTr("referenced")
                                font.pointSize: Theme.fontSize
                                color: tableRow.ListView.isCurrentItem && tableList.activeFocus ? Theme.selectionFg : Theme.fgMuted
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                tableList.currentIndex = tableRow.index;
                                tableList.forceActiveFocus(Qt.MouseFocusReason);
                                dialog.toggleRow(tableRow.modelData);
                            }
                        }
                    }

                    FocusRing {
                        shown: tableList.activeFocus
                        inset: true
                    }
                }

                QCheckBox {
                    id: refsBox

                    text: qsTr("Include tables they reference")
                    checked: true
                    Accessible.description: qsTr("Adds the tables that the chosen ones point at through foreign keys, so the dump can be restored on its own.")
                }

                Text {
                    Layout.fillWidth: true
                    text: dialog.selectedRows.length === 0 ? qsTr("No table chosen yet.") : dialog.effectiveRows.length > dialog.selectedRows.length ? qsTr("%1 chosen, %2 more by reference.").arg(dialog.selectedRows.length).arg(dialog.effectiveRows.length - dialog.selectedRows.length) : qsTr("%1 chosen.").arg(dialog.selectedRows.length)
                    font.pointSize: Theme.fontSize
                    color: Theme.fgMuted
                    wrapMode: Text.WordWrap

                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }
            }
        }

        // ---- restore: what it does and the confirmation ----

        ColumnLayout {
            Layout.fillWidth: true
            visible: !dialog.isDump && dialog.info.supported === true
            spacing: Theme.spacing * 2

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacing

                Icon {
                    Layout.alignment: Qt.AlignTop
                    text: Icons.triangleAlert
                    color: Theme.danger
                }

                Text {
                    id: warning

                    Layout.fillWidth: true
                    text: qsTr("This writes into the database and cannot be undone, unless it fails: then everything it did is rolled back. Make a dump first if you need a way back.")
                    font.pointSize: Theme.fontSize
                    font.bold: true
                    color: Theme.fgDefault
                    wrapMode: Text.WordWrap

                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }
            }

            Text {
                id: restoreFileHint

                Layout.fillWidth: true
                visible: dialog.isPostgres
                text: qsTr("A plain .sql script or a custom archive (.dump) made by pg_dump.")
                font.pointSize: Theme.fontSize
                color: Theme.fgMuted
                wrapMode: Text.WordWrap
            }
        }

        Text {
            id: pathLabel

            visible: dialog.info.supported === true
            text: dialog.isDump ? qsTr("File to write") : qsTr("File to restore from")
            font.pointSize: Theme.fontSize
            font.bold: true
            color: Theme.fgDefault
        }

        RowLayout {
            Layout.fillWidth: true
            visible: dialog.info.supported === true
            spacing: Theme.spacing

            QTextField {
                id: pathField

                Layout.fillWidth: true
                accessibleName: pathLabel.text
                onAccepted: dialog.submit()
            }

            QButton {
                id: browseBtn

                text: qsTr("Browse…")
                iconGlyph: Icons.folderOpen
                onClicked: dialog.chooseFile()
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: !dialog.isDump && dialog.info.supported === true
            spacing: Theme.spacing

            Text {
                id: phraseLabel

                Layout.fillWidth: true
                text: qsTr("To confirm, type %1").arg(dialog.controller.restorePhrase())
                font.pointSize: Theme.fontSize
                font.bold: true
                color: Theme.fgDefault
                wrapMode: Text.WordWrap
            }

            TypeToConfirm {
                id: phraseInput

                Layout.fillWidth: true
                expected: dialog.controller.restorePhrase()
                trimmed: true
                accessibleName: phraseLabel.text
                pendingText: qsTr("Restore stays disabled until the phrase matches exactly, capitals included.")
                matchText: qsTr("The phrase matches.")
                onAccepted: dialog.submit()
            }

            Text {
                id: nameLabel

                Layout.fillWidth: true
                visible: dialog.info.production === true
                text: qsTr("This is a production connection. Also type the name of the database: %1").arg(dialog.info.database ?? "")
                font.pointSize: Theme.fontSize
                font.bold: true
                color: Theme.fgDefault
                wrapMode: Text.WordWrap
            }

            TypeToConfirm {
                id: nameInput

                Layout.fillWidth: true
                visible: dialog.info.production === true
                expected: dialog.info.database ?? ""
                trimmed: true
                accessibleName: qsTr("Database name")
                pendingText: qsTr("Restore stays disabled until the name matches exactly, capitals included.")
                onAccepted: dialog.submit()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: dialog.startError !== ""
            spacing: Theme.spacing

            Icon {
                Layout.alignment: Qt.AlignTop
                text: Icons.circleAlert
                color: Theme.danger
            }

            Text {
                Layout.fillWidth: true
                text: dialog.startError
                font.pointSize: Theme.fontSize
                font.bold: true
                color: Theme.danger
                wrapMode: Text.WordWrap

                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
        }
    }
}
