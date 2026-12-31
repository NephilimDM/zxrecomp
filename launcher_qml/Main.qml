// ZX Recomp's Big Picture in Qt Quick: the 1920 x 1080 design of launcher_bp.py, scaled to the window on the graphics
// card. backend (backend.py): the games, their pictures (image://zx/...), playing one, the controller's presses.
import QtQuick
import QtQuick.Window
import QtQuick.Effects

Window {
    id: win
    width: 1600
    height: 900
    visible: true
    visibility: startWindowed ? Window.Windowed : Window.FullScreen
    color: bg
    title: "ZX Recomp"

    readonly property color bg: "#101012"
    readonly property color line: "#2e2e33"
    readonly property color textColour: "#ececf0"
    readonly property color dim: "#9b9ba4"
    readonly property color panel: "#1a1a1e"
    readonly property color selColour: "#f0f0f2"
    readonly property color nameColour: "#6c6c74"
    readonly property string face: "Segoe UI"

    property int sel: backend.startIndex   // 0; --select: its game's (Recomp Launcher's tile of it)
    property int filterSel: 0
    // back from a game: a key still held from it (Down to reach its menu's Quit) goes on repeating here; those
    // repeats, and any key in the first moments, do nothing (they changed the filters: the user, 2026-12-04)
    property bool keysFromGame: false
    property real keysQuietUntil: 0   // the top line's filter lit (0 shown, 1 order): LB RB move it, Up Down change it
    property bool keys: true   // the keyboard or the mouse used last (their keys shown at the bottom); false: the controller
    property string mode: "shelf"   // the shelf; "options": the game's (Y); "menu": START's
    property var rows: []           // the options' or the menu's rows: {name, value}; value null: an action
    property int optSel: 0
    property var games: backend.games   // read from Python once a change, not at every binding
    property var game: games.length ? games[Math.min(sel, games.length - 1)] : null
    property var wi: ({"src": ""})   // the chosen game's character: its strip, frame size, k, layer, props (walker.py)
    property var wk: ({})            // where it is now and its frame (at every frame drawn)

    // the characters: none while a status shows (a search, a build: its line is theirs)
    readonly property bool statusShown: backend.status !== "" || backend.wait !== ""
    onStatusShownChanged: showWalker()
    function showWalker() { wi = backend.walkerShow(game && !backend.playing && mode === "shelf" && !statusShown ? game.name : "") }
    onGameChanged: { showWalker(); stopVideo(); videoRest.restart() }

    // the gamelist's video in the large screen's place once the choice rests (0.8 s), stopped by any move or a game, and
    // while a game is built (backend.building: the music waits too), back once it is over
    property bool videoOn: false
    property int videoSerial: 0
    function stopVideo() { if (videoOn) backend.videoStop(); videoOn = false; videoSerial = 0 }
    Timer {
        id: videoRest
        interval: 800
        onTriggered: if (game && !backend.playing && !backend.building && win.mode === "shelf") win.videoOn = backend.videoStart(game.name)
    }
    readonly property bool building: backend.building
    onBuildingChanged: if (building) stopVideo(); else videoRest.restart()
    FrameAnimation {   // a new picture of the video: shown at the next frame drawn
        running: win.videoOn
        onTriggered: { var s = backend.videoFrame(); if (s !== win.videoSerial) win.videoSerial = s }
    }
    onWidthChanged: { backend.setWindow(width, height); showWalker() }
    onHeightChanged: { backend.setWindow(width, height); showWalker() }
    Component.onCompleted: {
        backend.setWindow(width, height); showWalker()
        if (backend.builtCount === 0) {   // nothing to play yet: the menu, on Games folder (the notice on the left)
            openPanel("menu")
            var i = rows.findIndex(r => r.name.indexOf("Games folder") === 0)
            if (i >= 0) { optSel = i; rowCursor.jump = true }
        }
    }
    // a key or button named as the input used last: the keyboard's (and the mouse's) or the controller's
    function keyName(what) {
        return (keys ? {"a": "Enter", "b": "Esc", "lb": "PgUp / PgDn", "start": "Esc"}
                     : {"a": "A", "b": "B", "lb": "LB / RB", "start": "START"})[what]
    }

    FrameAnimation {   // the character's steps at the game's pace, drawn in time with the screen
        running: win.wi.src !== "" && !backend.playing
        onTriggered: win.wk = backend.walkerTick(frameTime)
    }

    // a move: left, right, up, down (5 at a time), the ends going round; LB RB the filter; LT RT a jump, letter X a title's first; SELECT a favourite; A plays
    // the panel on the right: the game's options (Y), START's menu, the browser (a game's copy, the games folder), a
    // page of text (a game's controls, about); one opened from another goes back to it with B
    property string panelFor: ""     // the game the options, the browser or the text are for ("" the menu's)
    property string panelTitle: ""
    property string panelHeading: ""
    property string browseWant: ""   // "file": a game's copy; "folder": the games folder
    property string browsePath: ""
    property var panelStack: []

    function setPanel(m, newRows, title) {
        mode = m; rows = newRows; panelHeading = title; optSel = 0; rowCursor.jump = true
        stopVideo(); showWalker()
    }
    function openPanel(m) {   // the options or the menu, from the shelf
        panelStack = []
        panelFor = m === "options" ? game.name : ""
        panelTitle = m === "options" ? game.title : ""
        setPanel(m, backend.rows(panelFor), m === "options" ? "Options - this game" : "Menu - what every game starts with")
    }
    function pushPanel() {
        if (mode !== "shelf")
            panelStack.push({"mode": mode, "rows": rows, "heading": panelHeading, "optSel": optSel, "panelFor": panelFor})
    }
    function openBrowse(want, name, title) {
        pushPanel()
        browseWant = want; panelFor = name; panelTitle = title
        browseTo(backend.startDir(name))
    }
    function browseTo(path) {
        var r = backend.browse(path, browseWant)
        browsePath = r.path
        var where = r.path === "" ? "the drives" : (r.path.length > 44 ? "..." + r.path.slice(-41) : r.path)
        setPanel("browse", r.rows, (browseWant === "file" ? "Your copy of " + panelTitle : "Your games folder") + ": " + where)
    }
    function openText(what, name) {
        pushPanel()
        var t = backend.text(what, name)
        setPanel("text", t.lines.map(l => ({"name": l, "value": null})), t.title)
    }
    function backPanel() {   // B: the panel this one came from, else the shelf
        if (!panelStack.length)
            return closePanel()
        var p = panelStack.pop()
        panelFor = p.panelFor; mode = p.mode; panelHeading = p.heading; rowCursor.jump = true
        rows = p.mode === "options" || p.mode === "menu" ? backend.rows(p.panelFor) : p.rows   // a copy chosen: shown
        optSel = Math.min(p.optSel, rows.length - 1)
    }
    function closePanel() { panelStack = []; mode = "shelf"; showWalker(); videoRest.restart() }
    function changeRow(step) {
        var r = backend.change(panelFor, optSel, step)
        rows = r.rows
        if (r.open) {   // the row opens another panel: browse:file|folder:<game>, text:controls|about:<game>
            var parts = r.open.split(":")
            if (parts[0] === "browse")
                openBrowse(parts[1], parts[2], panelTitle)
            else
                openText(parts[1], parts[2])
        }
    }

    function press(what) {
        if (backend.playing)
            return
        if (backend.wait !== "") {   // the search or Build all: nothing but OK, once it has ended
            if (backend.waitNote !== "" && ["a", "b", "esc", "start"].indexOf(what) >= 0) {
                backend.waitOk()
                closePanel()   // the menu it started from: the shelf, its new games and their characters
            }
            return
        }
        if (mode !== "shelf") {   // a panel: up, down round the ends
            if (what === "up" || what === "down") {
                var was = optSel
                optSel = (optSel + (what === "down" ? 1 : -1) + rows.length) % rows.length
                rowCursor.jump = Math.abs(optSel - was) > 1   // gone round: there at once, not down the whole list
            } else if (mode === "browse") {   // A: into a drive or folder, or this file or folder chosen; B: up
                var row = rows[optSel]
                if (what === "a" && (row.kind === "file" || row.kind === "use")) {
                    backend.chose(browseWant, panelFor, row.path)
                    closePanel()
                } else if (what === "a" && row.kind !== "none")
                    browseTo(row.path)
                else if (what === "b" || what === "esc")
                    browsePath === "" ? backPanel() : browseTo(rows[0].path)
            } else if (mode === "text") {
                if (what === "a" || what === "b" || what === "esc")
                    backPanel()
            } else if (what === "a" || ((what === "left" || what === "right") && rows[optSel].value != null))
                changeRow(what === "left" ? -1 : 1)
            else if (what === "b" || what === "esc" || (what === "y" && mode === "options") || (what === "start" && mode === "menu"))
                backPanel()
            return
        }
        if (what === "y" && game)
            return openPanel("options")
        if (what === "start" || what === "esc")
            return openPanel("menu")
        if (what === "up" || what === "down")   // the lit filter: its value back or on, the shelf with it
            return changeFilter(filterSel, what === "down" ? 1 : -1)
        var n = games.length
        if (what === "left" || what === "right") {
            if (!n)
                return
            var step = what === "left" ? -1 : 1, last = n - 1, end = step < 0 ? 0 : last
            if (sel === end) {   // round to the other end: the cursor there at once, not gliding along the shelf
                shelf.jump = true
                sel = last - end
            } else
                sel = Math.max(0, Math.min(last, sel + step))
        } else if (what === "lb" || what === "rb") {
            filterSel = 1 - filterSel
        } else if (what === "lt" || what === "rt") {   // the letter, year or publisher before or after
            if (n) {
                var to = backend.jump(sel, what === "rt" ? 1 : -1)
                goTo(to[0], to[1])
            }
        } else if (what.startsWith("letter ")) {
            var at = backend.letter(sel, what[7])
            if (n && games[at].title.toUpperCase().startsWith(what[7]))
                goTo(at, what[7])
        } else if (what === "select" && game) {   // among the favourites, at the start, or back in its place: still the one chosen
            shelf.jump = true
            sel = backend.favourite(game.name)
        } else if (what === "x" && game && game.ready && game.contSlot) {
            backend.cont(game.name)
        } else if (what === "a" && game) {
            if (game.ready)
                backend.play(game.name)
            else if (!game.busy)   // not built yet: the player's copy, chosen in the browser, then built
                openBrowse("file", game.name, game.title)
        }
    }

    property string jumped: ""   // where a jump along the shelf went, large for a moment (jumping): the letter, the year, the publisher
    property bool jumping: false
    function goTo(i, where) {
        if (i !== sel)
            shelf.jump = Math.abs(i - sel) > 7   // farther than the shelf shows: there at once
        sel = i
        if (where !== "") { jumped = where; jumping = true; jumpedRest.restart() }
    }
    Timer { id: jumpedRest; interval: 700; onTriggered: win.jumping = false }
    function changeFilter(which, step) {   // the game chosen stays chosen if it is still there
        if (!backend.pills[which][1])   // the order in Recent: always the last played first
            return
        shelf.jump = true
        sel = backend.refilter(which, step, game ? game.name : "")
    }
    function pillPress(which, step) {   // a filter clicked (or its wheel, its triangles): lit and changed
        if (mode !== "shelf")
            closePanel()
        filterSel = which
        changeFilter(which, step)
    }

    Connections {
        target: backend
        function onPressed(what) { win.keys = false; win.press(what) }
        function onGamesChanged() {   // the game whose options are open: gone from the shelf (built: not "Not built yet"
            if (win.mode !== "options")   // any more) or another one there now: the panel closes, never another game's rows
                return
            var i = backend.games.findIndex(g => g.name === win.panelFor)   // read now: win.games may not have followed yet
            if (i < 0)
                win.closePanel()
            else
                win.sel = i
        }
        function onPlayingChanged() {
            if (backend.playing) win.stopVideo()
            else {
                win.keysFromGame = true
                win.keysQuietUntil = Date.now() + 400
                win.requestActivate(); videoRest.restart()
            }
            win.showWalker()
        }
    }

    // a picture with rounded corners on its soft shadow; dim darkens it (the shelf's other games)
    component Card: Item {
        id: card
        property url source
        property real radius: 14
        property real blur: 28
        property bool pixelated: true
        property bool fit: false   // the picture's own proportions, black round it (a video)
        property real dim: 0
        RectangularShadow {
            anchors.fill: parent
            radius: card.radius
            blur: card.blur
            offset.y: card.blur / 3
            color: "#b0000000"
        }
        Rectangle {
            anchors.fill: parent
            radius: card.radius
            color: panel
            border.color: line
            border.width: 2
            visible: pic.status !== Image.Ready
        }
        Rectangle { anchors.fill: parent; radius: card.radius; color: "black"; visible: card.fit }
        Image {
            id: pic
            anchors.fill: parent
            source: card.source
            fillMode: card.fit ? Image.PreserveAspectFit : Image.Stretch
            cache: false
            asynchronous: !card.fit   // a video's pictures at once: no gap between them
            smooth: !card.pixelated
            mipmap: !card.pixelated
            visible: false
        }
        Rectangle {
            id: corners
            anchors.fill: parent
            radius: card.radius
            visible: false
            layer.enabled: true
        }
        MultiEffect {
            anchors.fill: parent
            source: pic
            maskEnabled: true
            maskSource: corners
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
            visible: pic.status === Image.Ready
        }
        Rectangle {   // darker: the shelf's other games
            anchors.fill: parent
            radius: card.radius
            color: "black"
            opacity: card.dim
            Behavior on opacity { NumberAnimation { duration: 140 } }
        }
    }

    // the window's own pixels inside the scaled stage: the character's whole pixels (as launcher_bp's)
    component PixelLayer: Item {
        transformOrigin: Item.TopLeft
        scale: 1 / stage.scale
        x: -(win.width - 1920 * stage.scale) / 2 / stage.scale
        y: -(win.height - 1080 * stage.scale) / 2 / stage.scale
        width: win.width; height: win.height
    }

    // a short text in the Spectrum's own font (the ROM's, as the games' menu): whole window pixels each of its pixels
    // (px design pixels, rounded to the window's), so it stays sharp at any size; wrap: the width to wrap at
    component ZxText: Image {
        property string text
        property color color: textColour
        property real px: 2
        property real wrap: 0
        property bool elide: false   // with wrap: one line, the middle cut out (a file's long name: its start, its end)
        // with wrap: one line, a pixel size smaller if it would wrap (whole window pixels: at 1920 x 1080 a 2.5 is 3,
        // and "Ultimate Play the Game, 1985" went over two lines)
        property bool fit: false
        property int maxK: 0   // not larger than another line's (the state as the publisher above it)
        readonly property int k: Math.max(1, Math.min(maxK > 0 ? maxK : 99, fit && wrap > 0
                                             ? Math.min(Math.round(px * stage.scale),
                                                        Math.floor(wrap * stage.scale / (8 * Math.max(1, text.length))))
                                             : Math.round(px * stage.scale)))
        readonly property int cols: wrap > 0 ? Math.max(1, Math.floor(wrap * stage.scale / (8 * k))) : 0
        readonly property string shown: elide && cols && text.length > cols
                                        ? text.slice(0, cols - 9) + "..." + text.slice(-6) : text
        source: text === "" ? "" : "image://zx/text/" + k + "/" + color.toString().slice(1, 7) + "/"
                + (elide ? 0 : cols) + "/" + encodeURIComponent(shown)
        smooth: false
        width: implicitWidth / stage.scale
        height: implicitHeight / stage.scale
    }

    // two pictures crossing over when the source changes (the backdrop)
    component Fade: Item {
        id: fade
        property url source
        property bool front: false
        Image { id: a; anchors.fill: parent; asynchronous: true; opacity: fade.front ? 0 : 1; Behavior on opacity { NumberAnimation { duration: 260 } } }
        Image { id: b; anchors.fill: parent; asynchronous: true; opacity: fade.front ? 1 : 0; Behavior on opacity { NumberAnimation { duration: 260 } } }
        onSourceChanged: {
            if (front) a.source = source; else b.source = source
            front = !front
        }
    }

    Item {
        id: stage
        width: 1920
        height: 1080
        anchors.centerIn: parent
        scale: Math.min(win.width / 1920, win.height / 1080)
        focus: true
        Keys.onPressed: (e) => {
            e.accepted = true
            if (win.keysFromGame) {   // a key held from the game: its repeats, and the first moments, nothing
                if (e.isAutoRepeat || Date.now() < win.keysQuietUntil)
                    return
                win.keysFromGame = false
            }
            var keys = {}
            keys[Qt.Key_Left] = "left"; keys[Qt.Key_Right] = "right"; keys[Qt.Key_Up] = "up"; keys[Qt.Key_Down] = "down"
            keys[Qt.Key_Return] = "a"; keys[Qt.Key_Enter] = "a"; keys[Qt.Key_PageUp] = "lb"; keys[Qt.Key_PageDown] = "rb"
            keys[Qt.Key_Escape] = "esc"; keys[Qt.Key_Backspace] = "b"; keys[Qt.Key_Tab] = "y"; keys[Qt.Key_Space] = "x"   // no letters: a title's first
            if (!e.isAutoRepeat) keys[Qt.Key_F2] = "select"   // held: once
            win.keys = true
            if (e.key === Qt.Key_F11 || (e.key === Qt.Key_Return && (e.modifiers & Qt.AltModifier)))
                win.visibility = win.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
            else if (keys[e.key] !== undefined)
                win.press(keys[e.key])
            else if (e.key >= Qt.Key_A && e.key <= Qt.Key_Z && !(e.modifiers & (Qt.ControlModifier | Qt.AltModifier)))
                win.press("letter " + String.fromCharCode(e.key))
            e.accepted = true
        }

        MouseArea {   // a right click on the page: the menu (as in the games), or back from a panel; the wheel: along the shelf
            anchors.fill: parent
            acceptedButtons: Qt.RightButton
            onClicked: { win.keys = true; win.press(win.mode === "shelf" ? "start" : "b") }
            onWheel: (w) => { win.keys = true; if (win.mode === "shelf") win.press(w.angleDelta.y > 0 ? "left" : "right") }
        }

        Fade {   // behind everything: the gamelist's fanart lightly blurred, else the game's screen blurred and dark
            x: 0; y: 0; width: 1920; height: 1080
            source: game ? game.hero : ""
        }

        PixelLayer { id: backLayer }   // the character swimming or zigzagging in the corner: behind the page

        // the top line: rainbow and name, the count; the filters on the right
        Image { x: 96; y: 34; source: "image://zx/stripes/9/40" }
        ZxText {
            id: brand
            x: 192; y: 54 - height / 2
            text: "ZX Recomp"; px: 3
        }
        ZxText {
            id: countText
            x: brand.x + brand.width + 28; y: 56 - height / 2
            text: games.length ? (sel + 1) + " of " + games.length : "No games here"
            color: dim
            visible: x + width < filterKeys.x - 24   // never over the filters (the longest, at any window size)
        }
        ZxText {   // the jump along the shelf, as LB RB beside the filters (the line at the bottom is full)
            x: countText.x + countText.width + 40; y: countText.y
            visible: games.length > 7 && win.mode === "shelf" && x + width < filterKeys.x - 24
            text: win.keys ? "A-Z letter" : "LT RT " + (({"by Title": "letter", "by Year": "year", "by Publisher": "publisher"})[backend.pills[1][0]] || "skip")
            color: dim
        }
        Item {   // the search of the games folder, the builds: what they are doing, a bar for their count; on the
                 // buttons' line under the shelf, where the characters walk (they go over it), left of an open panel
            id: statusLine
            x: 96; width: (win.mode === "shelf" ? 1540 : 880) - x
            height: Math.max(statusText.height, 30); y: 1008 - 14 - height
            visible: backend.status !== "" && backend.wait === ""   // the waiting panel says it there
            Rectangle {   // the bar: its count, or a stretch going round without one
                id: bar
                visible: backend.progress > -2
                x: 0; y: (parent.height - height) / 2; width: 90; height: 8; radius: 4; color: line
                Rectangle {
                    height: parent.height; radius: 4; color: "#e5b25d"
                    width: backend.progress >= 0 ? Math.max(8, parent.width * backend.progress) : 30
                    SequentialAnimation on x {
                        running: backend.progress === -1
                        loops: Animation.Infinite
                        NumberAnimation { from: 0; to: 60; duration: 700; easing.type: Easing.InOutSine }
                        NumberAnimation { from: 60; to: 0; duration: 700; easing.type: Easing.InOutSine }
                    }
                }
            }
            ZxText {
                id: statusText
                x: bar.visible ? 104 : 0; anchors.verticalCenter: parent.verticalCenter
                text: backend.status; wrap: statusLine.width - x
                color: backend.progress > -2 ? "#e5b25d" : dim
            }
        }
        Row {
            id: filterRow
            anchors.right: parent.right
            anchors.rightMargin: 96
            y: 36
            spacing: 12
            Repeater {   // the games shown, their order: [text, changeable]
                model: backend.pills
                Rectangle {
                    id: pill
                    required property var modelData
                    required property int index
                    readonly property bool lit: index === win.filterSel
                    objectName: "filter" + index   // (tests find it so)
                    width: label.width + 36; height: 40; radius: 20
                    color: lit ? selColour : panel
                    Behavior on color { ColorAnimation { duration: 140 } }
                    MouseArea {   // a click lights it and changes it on, the wheel back or on
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: { win.keys = true; win.pillPress(pill.index, 1) }
                        onWheel: (w) => { win.keys = true; win.pillPress(pill.index, w.angleDelta.y > 0 ? -1 : 1) }
                    }
                    ZxText {
                        id: label
                        anchors.centerIn: parent
                        text: pill.modelData[0]
                        color: pill.lit ? "#141416" : pill.modelData[1] ? textColour : dim
                    }
                    Repeater {   // the lit one, if it can change: a triangle over it and under it (Up, Down; clicked too)
                        model: pill.lit && pill.modelData[1] ? [-1, 1] : []
                        Image {
                            required property int modelData
                            objectName: "arrow" + (modelData < 0 ? "Up" : "Down")   // (tests find it so)
                            readonly property int k: Math.max(1, Math.round(2 * stage.scale))
                            source: "image://zx/arrow/" + k + "/f0f0f2/" + (modelData < 0 ? "up" : "down")
                            smooth: false
                            width: implicitWidth / stage.scale; height: implicitHeight / stage.scale
                            x: (pill.width - width) / 2
                            y: modelData < 0 ? -height - 3 : pill.height + 3
                            MouseArea {
                                anchors.fill: parent; anchors.margins: -8
                                cursorShape: Qt.PointingHandCursor
                                onClicked: { win.keys = true; win.pillPress(pill.index, parent.modelData) }
                            }
                        }
                    }
                }
            }
        }
        ZxText {
            id: filterKeys
            anchors.right: filterRow.left; anchors.rightMargin: 16
            y: 56 - height / 2
            text: "LB RB"; color: dim
        }

        // the chosen game: its screen large, its name, publisher and year, state, blurb, the settings it starts with
        Card {
            x: 96; y: 96; width: 768; height: 576
            radius: 14; blur: 28
            fit: win.videoOn && win.videoSerial > 0
            pixelated: !fit
            source: fit ? "image://zx/video/" + win.videoSerial : (game ? game.cover : "")
            visible: game !== null
        }
        Item {
            // up to the corner right of it, where the characters swim and zigzag (launcher_bp CORNER: from x 1560)
            x: 928; y: 0; width: 612; height: 700
            visible: game !== null
            Column {   // the title (two lines at most), publisher and year, state
                id: heading
                y: 96
                visible: win.mode === "shelf" || win.mode === "options"
                spacing: 18
                ZxText { text: game ? game.title : ""; px: 4; wrap: 612 }
                ZxText { id: whoText; text: game ? game.who : ""; px: 2.5; wrap: 612; fit: true; color: dim }
                ZxText { text: game ? game.status : ""; px: 2.5; wrap: 612; fit: true; maxK: whoText.k; color: game ? game.statusColour : dim }
            }
            ZxText {   // the blurb too in the Spectrum's font (the user: only the Spectrum's), over the whole column
                id: blurb
                visible: win.mode === "shelf"
                y: heading.y + heading.height + 30
                text: game ? game.blurb : ""; px: 2; wrap: 612
            }
            Column {   // a long blurb pushes the facts down instead of running under them
                visible: win.mode === "shelf"
                y: blurb.y + blurb.height + 28
                spacing: 0
                Repeater {
                    model: game ? game.facts : []
                    Item {
                        required property var modelData
                        width: 612; height: 28
                        ZxText { id: factKey; text: parent.modelData[0]; color: dim }
                        ZxText {   // after the longest name ("Colour clash fix", 16 characters) and a space
                            x: 17 * 8 * factKey.k / stage.scale
                            text: parent.modelData[1]; wrap: 612 - x
                        }
                    }
                }
            }
        }
        ZxText {   // nothing on the shelf: why, and what to press (the input's own names)
            visible: game === null && win.mode === "shelf"
            anchors.horizontalCenter: parent.horizontalCenter
            y: 400 - height / 2
            readonly property string reach: " (" + win.keyName("lb") + " to reach it)"
            text: backend.filter === 0 ? "No game built yet. " + win.keyName("start") + ": your games folder. Down on Ready to play"
                                           + reach + ": the games not built yet."
                  : backend.filter === 1 ? "No game played yet. Up / Down on Recent" + reach + ": the others."
                  : "Every game is built. Up / Down on Not built yet" + reach + ": the games ready to play."
            wrap: 1500
            px: 3; color: dim
        }
        Column {   // nothing built: the menu opens on Games folder, this on its left (the input's own names)
            x: 96; y: 160; width: 760
            spacing: 36
            visible: win.mode === "menu" && backend.builtCount === 0
            ZxText { text: "No game built yet"; px: 4 }
            ZxText {
                text: "Choose your Games folder here: ZX Recomp looks in it for your tapes and snapshots, and builds each "
                      + "game it knows."
                wrap: 760; px: 2.5; color: dim
            }
            ZxText {
                text: "Or one game at a time: " + win.keyName("b") + " back to the games, Down: the games not built yet, "
                      + win.keyName("a") + " on one: choose your copy of it."
                wrap: 760; px: 2.5; color: dim
            }
        }

        // the shelf: the games' title screens, the chosen one lit by the rainbow cursor gliding to it
        ListView {
            id: shelf
            property bool jump: false   // the next move goes round an end: no glide
            visible: win.mode === "shelf"
            // 7 cards exactly (7 * 248 - 24): at the list's end chosenX is then its last position, not 16 past it,
            // which a ListView puts back inside (the names' row did: 16 off under the last cards)
            x: 96; y: 704; width: 1712; height: 168
            orientation: ListView.Horizontal
            spacing: 24
            interactive: false
            model: games
            currentIndex: sel
            highlightFollowsCurrentItem: false
            // as Big Picture's: the chosen game fourth from the left, but at the ends (7 cards show)
            readonly property real chosenX: Math.max(0, Math.min(sel - 3, games.length - 7)) * 248
            contentX: chosenX
            Behavior on contentX { enabled: !shelf.jump; NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
            onCurrentIndexChanged: Qt.callLater(() => { jump = false })
            // the list sent again (a game ended: its time played) puts a ListView back at its start, the binding not
            // evaluated again: the cursor stood over another card (the user, 2026-12-06; private/scripts/qml_shelf_reset.py)
            onModelChanged: { jump = true; contentX = Qt.binding(() => chosenX); Qt.callLater(() => { jump = false }) }
            // any other move of its own (the user, 2026-12-13: opened on Jetpac by --select, the real window showed the
            // shelf at its start, the cursor over Back to Skool; offscreen never): once the shelf rests, back on the
            // chosen game, at once
            onContentXChanged: settle.restart()
            Timer {
                id: settle
                interval: 250
                onTriggered: {
                    if (Math.abs(shelf.contentX - shelf.chosenX) > 0.5) {
                        shelf.jump = true
                        shelf.contentX = Qt.binding(() => shelf.chosenX)
                        Qt.callLater(() => { shelf.jump = false })
                    }
                    if (Math.abs(names.contentX - shelf.contentX) > 0.5)   // the names' the same
                        names.contentX = Qt.binding(() => shelf.contentX)
                }
            }
            Component.onCompleted: settle.restart()
            reuseItems: true
            delegate: Item {   // its picture rounded already (image://zx/thumb): no effect per card
                required property var modelData
                required property int index
                width: 224; height: 168
                RectangularShadow {
                    anchors.fill: parent
                    radius: 10; blur: 14; offset.y: 5
                    color: "#b0000000"
                }
                Rectangle {
                    anchors.fill: parent
                    radius: 10; color: panel; border.color: line; border.width: 2
                    visible: thumb.status !== Image.Ready
                }
                Image {
                    id: thumb
                    anchors.fill: parent
                    source: parent.modelData.thumb
                    asynchronous: true; smooth: true; mipmap: true
                }
                Rectangle {   // darker: the shelf's other games
                    anchors.fill: parent
                    radius: 10; color: "black"
                    opacity: parent.index === sel ? 0 : 0.45
                    Behavior on opacity { NumberAnimation { duration: 140 } }
                }
                Image {   // a favourite's
                    visible: parent.modelData.favourite
                    x: parent.width - width; y: 0; width: 36; height: 36
                    source: "image://zx/star/88/f5c518"
                    smooth: true; mipmap: true
                }
                MouseArea {   // a click chooses it; on the chosen one (or twice) it plays, as A
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        win.keys = true
                        if (parent.index === win.sel) win.press("a"); else win.sel = parent.index
                    }
                }
            }
            highlight: null
        }
        Item {   // the cursor: over the cards, its light falls on the neighbours; it breathes
            id: glow
            readonly property int spread: 18
            // where the chosen card ends up once the shelf has scrolled: both glide together
            property real tx: shelf.x + (sel - Math.max(0, Math.min(sel - 3, games.length - 7))) * 248 - spread
            x: tx; y: shelf.y - spread
            width: 224 + 2 * spread; height: 168 + 2 * spread
            visible: game !== null && win.mode === "shelf"
            Behavior on x { enabled: !shelf.jump; NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
            Image { anchors.fill: parent; source: "image://zx/glow/224/168/18" }
            Image {
                anchors.fill: parent
                source: "image://zx/glowlight/224/168/18"
                SequentialAnimation on opacity {
                    running: !backend.playing
                    loops: Animation.Infinite
                    NumberAnimation { from: 0; to: 1; duration: 800; easing.type: Easing.InOutSine }
                    NumberAnimation { from: 1; to: 0; duration: 800; easing.type: Easing.InOutSine }
                }
            }
        }
        ListView {   // every card's name under it, over the cursor's light (the chosen one's bright)
            id: names
            visible: win.mode === "shelf"
            x: shelf.x; y: shelf.y + 168 + 14; width: shelf.width; height: 80
            orientation: ListView.Horizontal
            spacing: 24
            interactive: false
            model: games
            reuseItems: true
            contentX: shelf.contentX
            onModelChanged: contentX = Qt.binding(() => shelf.contentX)   // as the shelf's: back at its start otherwise
            onContentXChanged: settle.restart()
            delegate: Item {
                required property var modelData
                required property int index
                width: 224; height: 80
                ZxText {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: parent.modelData.title; wrap: 224
                    color: parent.index === sel ? textColour : nameColour
                }
            }
        }

        Rectangle {   // where a jump along the shelf went: over the large screen, never over the words beside it
            x: 480 - width / 2; y: 384 - height / 2
            readonly property bool star: win.jumped === "\u2605"   // the favourites: not in the Spectrum's font
            width: (star ? 160 : jumpedText.width) + 96; height: jumpedText.height + 72
            radius: 20; color: "#e6101014"; border.color: line; border.width: 2
            opacity: win.jumping && win.mode === "shelf" ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 140 } }
            ZxText {
                id: jumpedText
                anchors.centerIn: parent
                visible: !parent.star
                text: parent.star ? "A" : win.jumped
                px: text.length > 4 ? 6 : 20; wrap: 660; fit: true
            }
            Image {
                anchors.centerIn: parent
                visible: parent.star
                width: 160; height: 160
                source: "image://zx/star/160/f5c518"
                smooth: true; mipmap: true
            }
        }

        // the buttons along the bottom
        Rectangle { x: -2000; y: 1008; width: 6000; height: 1; color: line }
        Row {
            id: buttons
            x: 96; y: 1044 - 20
            // 56 apart, closer when they would reach the stripes (x 1664): Continue and the keyboard's longer key names
            spacing: Math.max(12, Math.min(56, (1640 - 96 - itemsWidth()) / Math.max(1, hintRep.count - 1)))
            function itemsWidth() {
                var w = 0
                for (var i = 0; i < hintRep.count; i++)
                    if (hintRep.itemAt(i))
                        w += hintRep.itemAt(i).width
                return w
            }
            Repeater {   // [the press, what it does]: drawn as the controller's button or the keyboard's key
                id: hintRep
                model: backend.wait !== "" ? (backend.waitNote !== "" ? [["a", "OK"]] : [])
                       : win.mode === "shelf"
                       ? (!game || game.busy ? [] : [["a", game.ready ? "Play" : "Choose your copy"]])
                         .concat(game && game.ready && !game.busy && game.contSlot   // a save state: Continue, its slot and time under it
                                 ? [["x", "Continue", "slot " + game.contSlot + ", " + game.contWhen]] : [])
                         .concat(game ? [["y", "Options"], ["select", ""]] : []).concat([["rb", "Filter"]])
                         .concat(game && game.ready && !game.busy && game.contSlot ? [] : [["move", "Change"]])   // no room for it with Continue: the lit filter's arrows say it
                         .concat([["start", "Menu"]])
                       : win.mode === "browse" ? [["a", "Open or choose"], ["b", "Up"], ["move", "Move"]]
                       : win.mode === "text" ? [["b", "Back"], ["move", "Scroll"]]
                       : [["a", win.mode === "options" ? "Change" : "OK"], ["b", "Back"], ["change", "Change"], ["move", "Move"]]
                Item {
                    id: hintItem
                    required property var modelData
                    readonly property string what: modelData[0]
                    readonly property var disc: ({"a": "5cb85c", "b": "d9534f", "x": "3b7dd8", "y": "e8b23a"})
                    readonly property string padName: ({"a": "A", "b": "B", "x": "X", "y": "Y", "rb": "LB RB", "start": "START", "select": "SELECT",
                                                        "move": "Up Down", "change": "Left Right"})[what]
                    readonly property string keyName: ({"a": "Enter", "b": "Esc", "x": "Space", "y": "Tab", "rb": "PgUp PgDn", "start": "Esc", "select": "F2",
                                                        "move": "Up Down", "change": "Left Right"})[what]
                    width: hintRow.width; height: 40
                    Row {
                        id: hintRow
                        spacing: 12
                        Item {   // the controller's: a coloured disc with its letter, else its name
                            width: hintItem.disc[hintItem.what] ? 40 : padText.width; height: 40
                            visible: !win.keys
                            Image {
                                anchors.fill: parent
                                visible: hintItem.disc[hintItem.what] !== undefined
                                source: visible ? "image://zx/disc/40/" + hintItem.disc[hintItem.what] : ""
                            }
                            ZxText {
                                id: padText
                                anchors.centerIn: parent
                                text: hintItem.padName; px: 2.5
                                color: hintItem.disc[hintItem.what] ? "#101012" : textColour
                            }
                        }
                        Rectangle {   // the keyboard's: a key with its name
                            width: keyText.width + 20; height: 36; y: 2; radius: 7
                            visible: win.keys
                            color: "transparent"; border.color: dim; border.width: 2
                            ZxText { id: keyText; anchors.centerIn: parent; text: hintItem.keyName; px: 2 }
                        }
                        Item {
                            width: hintItem.what === "select" ? 40 : Math.max(hint.width, sub.width); height: 40
                            Image {   // SELECT's: a star, gold on a favourite (no room for the word beside Continue)
                                visible: hintItem.what === "select"
                                width: 40; height: 40
                                source: visible ? "image://zx/star/80/" + (win.game && win.game.favourite ? "f5c518" : "9b9ba4") : ""
                                smooth: true; mipmap: true
                            }
                            ZxText { id: hint; anchors.verticalCenter: parent.verticalCenter; text: hintItem.modelData[1]; px: 2.5 }
                            ZxText {   // a line under it (Continue's slot and time)
                                id: sub; y: 36
                                text: hintItem.modelData.length > 2 ? hintItem.modelData[2] : ""; px: 2; color: dim
                            }
                        }
                    }
                    MouseArea {   // a click does it (move and change: none)
                        anchors.fill: parent
                        enabled: hintItem.what !== "move" && hintItem.what !== "change"
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: { win.keys = true; win.press(hintItem.what) }
                    }
                }
            }
        }
        Image { x: 1664; y: 1008; source: "image://zx/stripes/22/72" }

        // the options (from under the game's state) or the menu (from the top): a panel on the right down to the buttons
        Item {
            id: panelArea
            visible: win.mode !== "shelf"
            readonly property int panelTop: win.mode === "options" ? 300 : 96   // the browser, the text: from the top
            x: 904; y: panelTop; width: 944; height: 1008 - 12 - panelTop
            Rectangle { anchors.fill: parent; radius: 18; color: "#d7141418"; z: -2 }   // under the cursor (z -1): it hid its rainbow
            ZxText {
                id: panelHead
                x: 24; y: 20
                text: win.panelHeading
                color: dim; wrap: 880
            }
            ListView {   // a page of text: its lines, wrapped, scrolled by up and down
                id: textList
                visible: win.mode === "text"
                x: 24; y: panelHead.y + panelHead.height + 20; width: 880; height: parent.height - y - 20
                clip: true
                interactive: false
                model: win.mode === "text" ? win.rows : []
                currentIndex: win.optSel
                highlight: Item {}
                highlightFollowsCurrentItem: true
                highlightRangeMode: ListView.ApplyRange
                preferredHighlightBegin: 0
                preferredHighlightEnd: height
                highlightMoveDuration: 140
                spacing: 18
                delegate: ZxText {
                    required property var modelData
                    x: 12
                    text: modelData.name; px: 2; wrap: 856
                }
            }
            MouseArea {   // the panel: the wheel moves the cursor, a right click goes back
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                onClicked: { win.keys = true; win.press("b") }
                onWheel: (w) => { win.keys = true; win.press(w.angleDelta.y > 0 ? "up" : "down") }
            }
            ListView {
                id: rowList
                visible: win.mode !== "text"
                readonly property int rh: 46
                readonly property int shown: Math.floor((1008 - 26 - panelArea.panelTop - y) / rh)   // the rows that fit
                readonly property int first: Math.max(0, Math.min(win.optSel - (shown - 1), win.rows.length - shown))
                x: 24; y: panelHead.y + panelHead.height + 20; width: 896; height: shown * rh
                clip: true
                interactive: false
                model: win.rows
                contentY: first * rh
                Behavior on contentY { enabled: !rowCursor.jump; NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
                delegate: Item {
                    required property var modelData
                    required property int index
                    width: 896; height: rowList.rh
                    MouseArea {   // pointing chooses the row, a click does it (A: changes it, opens it), a right click: back
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        cursorShape: Qt.PointingHandCursor
                        onEntered: if (win.optSel !== parent.index) { rowCursor.jump = false; win.optSel = parent.index }
                        onClicked: (m) => {
                            win.keys = true
                            if (m.button === Qt.RightButton) return win.press("b")
                            win.optSel = parent.index
                            win.press("a")
                        }
                        onWheel: (w) => { win.keys = true; win.press(w.angleDelta.y > 0 ? "up" : "down") }
                    }
                    ZxText {
                        x: 12; anchors.verticalCenter: parent.verticalCenter
                        text: parent.modelData.name; px: 2.5; elide: true
                        wrap: parent.modelData.value != null ? 620 : 860
                    }
                    ZxText {
                        anchors.right: parent.right; anchors.rightMargin: 16; anchors.verticalCenter: parent.verticalCenter
                        visible: parent.modelData.value != null   // null or undefined: an action, no value
                        text: parent.modelData.value != null ? parent.modelData.value : ""
                        px: 2.5; color: parent.modelData.value === "on" ? "#7fd18b" : textColour
                    }
                }
            }
            Image {   // the cursor: a row edged in the rainbow, gliding to the next
                id: rowCursor
                visible: win.mode !== "text"
                property bool jump: false
                x: 12; z: -1
                y: rowList.y + (win.optSel - rowList.first) * rowList.rh + 2
                // drawn at the window's pixels (scaled up, its 2-pixel rainbow edge was blurred)
                source: "image://zx/row/" + Math.round(908 * stage.scale) + "/" + Math.round(42 * stage.scale) + "/"
                        + Math.max(2, Math.round(2 * stage.scale)) + "/" + Math.round(10 * stage.scale)
                width: implicitWidth / stage.scale; height: implicitHeight / stage.scale
                Behavior on y { enabled: !rowCursor.jump; NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
                onYChanged: Qt.callLater(() => { rowCursor.jump = false })
            }
            ZxText { x: 896; y: 30; text: "^"; color: dim; visible: win.mode !== "text" && rowList.first > 0 }
            ZxText {
                x: 896; y: rowList.y + rowList.height; text: "v"; color: dim
                visible: win.mode !== "text" && rowList.first + rowList.shown < win.rows.length
            }
        }

        PixelLayer { id: frontLayer }   // the character on the buttons' line: over the page

        // the search of the games folder or Build every game again, started by the player, and the update of the games
        // at start: everything waits under this panel (its progress), then how it went and OK; then the shelf, its new
        // games, the characters
        Item {
            anchors.fill: parent
            z: 100
            visible: backend.wait !== ""
            Rectangle { x: -2000; y: -2000; width: 6000; height: 6000; color: "#b8000000" }   // the page behind, dimmed
            MouseArea {   // nothing behind it takes a click; a click once it has ended: OK
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                onClicked: { win.keys = true; win.press("a") }
                onWheel: (w) => {}
            }
            Rectangle {
                width: 1100; height: waitCol.height + 96; radius: 18
                anchors.centerIn: parent
                color: "#f2141418"; border.color: line; border.width: 2
                Column {
                    id: waitCol
                    x: 48; y: 48; width: 1004
                    spacing: 34
                    ZxText { text: backend.wait === "rebuild" ? "Building every game again"
                                   : backend.wait === "update" ? "Updating your games" : "Looking for your games"; px: 4 }
                    Rectangle {   // its count, or a stretch going round without one
                        visible: backend.waitNote === ""
                        width: parent.width; height: 10; radius: 5; color: line
                        Rectangle {
                            height: parent.height; radius: 5; color: "#e5b25d"
                            width: backend.progress >= 0 ? Math.max(10, parent.width * backend.progress) : 120
                            SequentialAnimation on x {
                                running: backend.progress === -1 && backend.waitNote === ""
                                loops: Animation.Infinite
                                NumberAnimation { from: 0; to: 884; duration: 1200; easing.type: Easing.InOutSine }
                                NumberAnimation { from: 884; to: 0; duration: 1200; easing.type: Easing.InOutSine }
                            }
                        }
                    }
                    ZxText {   // what it is doing, then how it went
                        text: backend.waitNote !== "" ? backend.waitNote   // the title says what it is: not again here
                              : backend.wait === "update" ? backend.status   // the update, then the search: each says what it is
                              : backend.status.replace(/^(Looking for your games|Building every game again): /, "")
                        wrap: 1004; px: 2.5
                        color: backend.waitNote !== "" ? textColour : dim
                    }
                    Rectangle {   // OK, once it has ended (A, Enter or a click)
                        visible: backend.waitNote !== ""
                        width: okText.width + 72; height: 52; radius: 26; color: selColour
                        ZxText { id: okText; anchors.centerIn: parent; text: "OK  (" + win.keyName("a") + ")"; color: "#141416"; px: 2.5 }
                        MouseArea {
                            anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                            onClicked: { win.keys = true; win.press("a") }
                        }
                    }
                }
            }
        }

        Item {   // the character and its props together, over the page (on the line) or behind it (in the corner)
            id: walkLayer
            parent: win.wi.front ? frontLayer : backLayer
            width: parent ? parent.width : 0; height: parent ? parent.height : 0
            visible: win.wi.src !== "" && !backend.playing

        Item {   // the character: its strip in the window's pixels, one frame shown (mirrored walking left)
            id: walkerItem
            visible: win.wk.x !== undefined
            x: win.wk.x || 0; y: win.wk.y || 0; z: win.wk.z || 0
            scale: win.wk.zoom || 1; transformOrigin: Item.TopLeft; opacity: win.wk.alpha === undefined ? 1 : win.wk.alpha   // the takeoff's
            width: (win.wi.w || 0) * (win.wi.k || 1); height: (win.wi.h || 0) * (win.wi.k || 1)
            clip: true
            Image {
                source: win.wi.src
                smooth: win.wi.smooth || false; mipmap: smooth   // a picture bigger than its place (Travel with Trashman's lorry)
                mirror: win.wk.mirror || false
                width: (win.wi.n || 1) * walkerItem.width; height: walkerItem.height
                x: -(win.wk.mirror ? win.wi.n - 1 - (win.wk.frame || 0) : (win.wk.frame || 0)) * walkerItem.width
            }
        }
        Repeater {   // its game's props: jumped on the line, gone round in the corner (in front or behind by depth)
            model: win.wi.props || []
            Item {
                required property var modelData
                x: modelData.x; y: modelData.y; z: modelData.z
                width: modelData.sw * win.wi.k; height: modelData.sh * win.wi.k
                clip: true
                Image {
                    source: win.wi.propsSrc
                    smooth: false
                    x: -parent.modelData.sx * win.wi.k; y: -parent.modelData.sy * win.wi.k
                    width: implicitWidth * win.wi.k; height: implicitHeight * win.wi.k
                }
            }
        }
        }
    }

    Rectangle {   // a game running: the window waits for it
        anchors.fill: parent
        color: bg
        opacity: backend.playing ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 200 } }
        Text {
            anchors.centerIn: parent
            text: "Playing " + backend.playingTitle + "..."
            color: dim; font.family: face; font.pixelSize: 30 * stage.scale; font.weight: Font.DemiBold
        }
    }
}
