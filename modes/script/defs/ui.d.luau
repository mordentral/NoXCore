-- The UI API: the global `nox` a mode's UI script sees on a NoX Core client
-- (modes/script/src/script_ui.cpp registers it; a test checks that every function there is
-- declared here). Read by the map editor's Luau diagnostics and its Mod Reference panel. Each
-- function: one "--- " doc line, then its declaration on one line.

type NoxColour = string | { number }
-- frame, clickThrough and hud are UI API 3's: frame = false draws no frame, title or background
-- (any y on the screen); clickThrough = true leaves clicks, the wheel and the mouse over it to the
-- game; hud = true hides it whenever the game hides its HUD and draws it under the framed windows.
-- anchor (UI API 3 and up): "topleft", "top", "topright", "left", "right", "bottomleft", "bottom"
-- or "bottomright" keeps the window's distance (x, y in the 640 x 480) to that edge or corner of
-- the whole view on a wider or taller screen; none or "center": centred with the 640 x 480.
-- UI API 6: a window may lie anywhere on the whole view (nox.view) and be as big as it, and is kept
-- to it when the view changes; cover = true hides the game's own HUD pieces (the spell bar, meters,
-- potion slots, weapon panel, buffs, summon cage, ability strip) while the window is open.
type NoxWindowSpec = { title: string?, x: number?, y: number?, w: number?, h: number?, frame: boolean?, clickThrough: boolean?, hud: boolean?, anchor: string?, cover: boolean? }
-- The whole view in the UI's units (UI API 6): x, y its top left (negative past the 640 x 480).
type NoxView = { x: number, y: number, w: number, h: number }
type NoxTooltipLine = { any } | string -- { text, colour? }, or a white line's text
-- keep is UI API 4's: true keeps the label while its object is out of the client's world.
-- click is UI API 5's: true makes a left click on the label the UI's (ui.labelClick), never the game's.
type NoxLabelOptions = { show: string?, near: number?, offset: number?, keep: boolean?, click: boolean? }

declare nox: {
    --- # Windows
    --- Opens (or moves) the window `id`, framed and labelled as the server's (UI API 3: or bare, click-through, a HUD piece), in the game's 640 x 480 units (UI API 6: anywhere on the whole view, as big as it; cover hides the game's HUD pieces).
    window: (id: string, spec: NoxWindowSpec) -> (),
    --- Closes the window `id`.
    closeWindow: (id: string) -> (),
    --- # Drawing (inside ui.draw)
    --- Fills a box in the window being drawn; a colour is a name ("gold", "dim"...) or { r, g, b [, a] }.
    box: (x: number, y: number, w: number, h: number, colour: NoxColour?) -> (),
    --- Draws a box's outline in the window being drawn.
    outline: (x: number, y: number, w: number, h: number, colour: NoxColour?) -> (),
    --- Draws text at its top left in the window being drawn (at most 256 bytes); size 1-4 times the UI's text (UI API 5: 1.5 or 2 for a title; a client before it draws it at 1).
    text: (text: string, x: number, y: number, colour: NoxColour?, size: number?) -> (),
    --- How wide the client draws `text` (at size, UI API 5), in the UI's units.
    textWidth: (text: string, size: number?) -> number,
    --- Draws a line from (x1, y1) to (x2, y2) in the window being drawn, width 1-8 (UI API 3).
    line: (x1: number, y1: number, x2: number, y2: number, colour: NoxColour?, width: number?) -> (),
    --- Shows { { text, colour? }, ... } (16 lines, 128 bytes each) at the mouse over everything this frame, kept on the screen (inside ui.draw, UI API 3; inside ui.itemTip, UI API 5: the item's, in the game's name's place).
    tooltip: (lines: { NoxTooltipLine }) -> (),
    --- Draws the game's own icon for a spell ("SPELL_FIREBALL") or a warrior's ability ("ABILITY_WARCRY") at its top left, its size or w x h; an unknown name draws nothing (UI API 4).
    spellIcon: (name: string, x: number, y: number, w: number?, h: number?) -> (),
    --- Marks a part of a frameless window that takes the mouse this frame; with any, the rest of it is click-through (inside ui.draw; 32 a window; UI API 4).
    hitArea: (x: number, y: number, w: number, h: number) -> (),
    --- Marks a place in the window being drawn that a click picks (a button, a cell, a row), for the game controller: the pad steps a highlight between them (the mouse there for your hover and tooltips) and clicks, right clicks, drags and scrolls there; start = true: the highlight starts on it (inside ui.draw; 256 a window; any UI API, but a client before it hasn't it: `if nox.padSpot then nox.padSpot(x, y, w, h) end`).
    padSpot: (x: number, y: number, w: number, h: number, start: boolean?) -> (),
    --- Keeps the game's own top-left icons (the enchantments' row) out of a box: they start below it ({x, y, w, h, anchor} as a window's; nil: none; UI API 5).
    hudReserve: (box: { x: number, y: number, w: number, h: number, anchor: string? }?) -> (),
    --- true keeps the HUD pieces (drawn, taking the mouse) and the labels up while the full map is open; false: hidden with it, as before (UI API 5; a client before it hasn't it: `if nox.overMap then nox.overMap(true) end`).
    overMap: (on: boolean?) -> (),
    --- # World labels (UI API 3)
    --- Labels an object (its net code: the server's nox.object(id).netCode) with up to 64 bytes; opts { show = "always" | "alt" | "near", near = 150, offset = 4, keep = false (UI API 4: kept while it's away, till nox.clearLabel or a map's load: clear it when your server says its object is gone), click = false (UI API 5: a left click on it goes to ui.labelClick, not the game) }; false over 128 labels (UI API 3).
    label: (object: number, text: string, colour: NoxColour?, opts: NoxLabelOptions?) -> boolean,
    --- Takes the label off an object (UI API 3).
    clearLabel: (object: number) -> (),
    --- Takes every label off (UI API 3).
    clearLabels: () -> (),
    --- # Talking to the server
    --- Sends a value (nil, booleans, numbers, strings, tables of them) to the server script's onUiMessage.
    send: (value: any) -> (),
    --- Answers the open choice (1-9), as the player saying its number would.
    answer: (index: number) -> (),
    --- # Pictures and sounds (UI API 2)
    --- Draws one of the mod's own pictures (assets\NAME.png) at its size, or scaled to w x h (UI API 2).
    image: (name: string, x: number, y: number, w: number?, h: number?) -> (),
    --- Draws a thing type's picture from the client's own art (thing.bin's name), centred on (x, y) (UI API 2); UI API 6: fitted into a w x h box (h none: w), its shape kept.
    thing: (typeName: string, x: number, y: number, w: number?, h: number?) -> (),
    --- # The game's pictures and the view (UI API 6)
    --- Draws any of the game's own pictures at (x, y) moved by its own draw offset as the game draws it (nox.gameImageSize gives it), its size or w x h (the HD pack's where it has one): a named image of thing.bin (its still, or its animation's first frame: UIButtonMed, BorderCornerUL, CreatureCageWolf, AirshipCaptainPic, CursorBitmap...), or with a whole number the video.bag image of that index (any frame of any animation, walls, floors, items: nox.gameImageIndex gives a name's). True: drawn; false: not in the client's art (no such name, an index past video.bag's, a negative or fractional one; draw your own then) (UI API 6).
    gameImage: (name: string | number, x: number, y: number, w: number?, h: number?) -> boolean,
    --- The width, height and own draw offset (w, h, ox, oy) of one of the game's pictures (a name or a video.bag index, as nox.gameImage takes them): drawn at its size at (x, y), its top left is at (x + ox, y + oy), so nox.gameImage(p, x - ox, y - oy) puts its top left at (x, y) and nox.gameImage(p, cx - ox - w / 2, cy - oy - h / 2) centres it on (cx, cy); nil: not in the client's art (UI API 6).
    gameImageSize: (name: string | number) -> (number?, number?, number?, number?),
    --- The video.bag index of a named image's still (frame 0 or none), or of its animation's frame (from 0), for nox.gameImage to step through an animation; nil: no such name or frame in the client's art (UI API 6).
    gameImageIndex: (name: string, frame: number?) -> number?,
    --- Draws a box in the game's own window look: filled (black, a colour, or false for none), the game's window border round it (10 units past its edge) (UI API 6).
    panel: (x: number, y: number, w: number, h: number, fill: (NoxColour | boolean)?) -> (),
    --- Keeps the window's later draws this frame inside a box of it; no box: the whole window again (inside ui.draw; UI API 6).
    clip: (x: number?, y: number?, w: number?, h: number?) -> (),
    --- The whole view in the UI's units: { x, y, w, h }, x and y negative where a wide or tall screen reaches past the 640 x 480 (UI API 6).
    view: () -> NoxView,
    --- Plays one of the mod's own sounds (assets\NAME.wav), volume 0-100 (UI API 2).
    sound: (name: string, volume: number?) -> (),
    --- Plays one of the game's own sounds by name, volume 0-100 (UI API 2).
    gameSound: (name: string, volume: number?) -> (),
    --- # Hotkeys (UI API 7)
    --- A global hotkey: `key` (nox.cfg's name: "H", "F5", "KP_1"; nil: none but what the player picks) works wherever the mouse is while no chat or console line is typed, `pad` ("North", "LT + North") on a game controller; given only when nothing of the game's or the player's has it, else false and why (the player is told too, and may pick another key in Options, Input Config). The same id again changes it; 16 at most (UI API 7).
    hotkey: (id: string, title: string, key: string?, pad: string?) -> (boolean, string?),
    --- The key and pad button hotkey `id` has now (nil: none), to show the player (UI API 7).
    hotkeyName: (id: string) -> (string?, string?),
    --- # The client
    --- The window under the mouse and the mouse in its units; nothing when it's over none (UI API 2).
    mouse: () -> (string?, number?, number?),
    --- Our player's { name, class, level, health, maxHealth, mana, maxMana } (read-only); nil out of a game (UI API 2).
    player: () -> { name: string, class: string, level: number, health: number, maxHealth: number, mana: number, maxMana: number }?,
    --- The client's clock in milliseconds.
    time: () -> number,
    --- The mode's name, as its windows are labelled.
    mode: () -> string,
    --- The UI API this client runs.
    api: number,
}

-- The hooks the script's table may have (the client calls each one it has), for the Mod
-- Reference: "--- @hook <call> | <doc>".
--- @hook start() | The UI is in: open its windows.
--- @hook tick(nowMs) | (UI API 4) Once a frame before the draws, the HUD shown or hidden: windows may open, move and close here.
--- @hook draw(window) | Each frame, each window: draw it (box, outline, text).
--- @hook click(window, x, y, button) | A click inside a window (its own units; button 1 left, 2 right with UI API 2): true takes it.
--- @hook key(window, key) | (UI API 2) A key ("0"-"9", arrows, "enter", "escape", "tab", "space", "f1"-"f12") with the mouse over a window: true takes it.
--- @hook drag(window, phase, x, y, button) | (UI API 3) A press in a window moved 3 units or more: phase "start" (at the press), "move", "end" (let go), in that window's units.
--- @hook mouseUp(window, x, y, button) | (UI API 3) A button let go over a window (pressed in one of the UI's windows), in its units.
--- @hook wheel(window, x, y, steps) | (UI API 3) The wheel over a window: steps > 0 up, < 0 down (the UI's, taken or not).
--- @hook labelClick(object) | (UI API 5) A left click on a label set with click = true (the topmost where labels overlap): its object's net code. The click never reaches the game.
--- @hook itemTip(code, where) | (UI API 5) Each frame the game would name an item under the mouse: its net code and "inventory", "weapon" (the weapon panel) or "ground"; nox.tooltip in it shows those lines in the name's place, none keeps the game's name.
--- @hook padStep(window, way, x, y) | (Any UI API) The game controller about to step its highlight "left", "right", "up" or "down" from (x, y) in a window (its units): move what the window shows (pan, scroll) so the next thing that way comes into view and return dx, dy, how far it moved (true: moved, by nothing to follow); the step is then taken among the spots drawn after. nil: the step as usual.
--- @hook hotkey(id, down) | (UI API 7) A hotkey's key or pad button went down (true) or up (false), wherever the mouse is.
--- @hook onMessage(value) | A value the server script sent (nox.send).
--- @hook onView(view) | A view as data ({ kind = "say" | "choice" | "table", ... }): true draws it (else it's shown as text).
