# Bliss Engine — Controls (input, actions, bindings)

## The input pipeline

```
DOM events (raw keys/buttons/wheel)
   │  forwarded verbatim — the shell knows nothing about game meaning
   ▼
Engine InputSystem (engine/input/input.h)
   │  raw device state: button_down/pressed/released, wheel, code_held, cursor
   │  bindings: code → action. Nothing else.
   │  delivers generic PRESSED / RELEASED events (wheel: pressed + delta)
   │  helpers: cursor position, per-frame cursor delta, held(action)
   │  CONTEXTS: route each press to the topmost context claiming it; the
   │  hold and release stay with that context (see below)
   ▼
Game code (C++: the project's ACTION TABLE + a frame hook, game/player.h)
   │  The project declares its actions — name, description, optional
   │  handler, default keys — in project.json "actions" (docs/project-json.md).
   │  The engine has none of its own. All gesture logic (click vs drag
   │  thresholds, double-clicks, modifiers) is game code built from the
   │  primitives above.
   ▼
Quantized sim commands (world_cmd_game) at tick boundaries
```

Rules that keep this honest: a binding is exactly code → action; every
action receives pressed/released and nothing else; digits, mouse buttons and
letters are all just inputs; **one input binds to exactly one action** (the
engine's bind() replaces) while an action may have several inputs; modifiers
are just held keys the game checks. The editor's controls dialog enumerates
the active table from the engine (`bliss_actions_json`) — adding an action is
one row in project.json "actions" and it appears in the dialog
automatically.

## Input contexts: who an action belongs to

A game is several things that want the same keys at different moments —
walking, a vehicle, a menu, a map. Read straight off `events()`/`held()`, an
action belongs to all of them at once. Contexts route it:

```cpp
bliss::InputSystem* in = game::player_input();
static bliss::InputContext walk = 0, vehicle = 0;
if (!in->context_live(walk)) {                     // the base: pushed once
    walk = in->context_push("walk");
    in->context_claim(walk, A_FIRE); in->context_claim(walk, A_USE);
}
// getting into the vehicle: it subscribes to what it handles
vehicle = in->context_push("vehicle");
in->context_claim(vehicle, A_FIRE); in->context_claim(vehicle, A_USE);
...
if (in->pressed_in(vehicle, A_FIRE)) fire_cannon();    // a press routed to the vehicle
if (in->held_in(walk, A_FIRE)) fire_rifle();           // held, and pressed for walking
...
in->context_remove(vehicle);                       // getting out
```

- A **press** goes to the topmost context that claims its action. A
  **modal** context (`context_push(name, true)`: a pause screen) takes every
  press that reaches it and drops the ones it does not claim.
- The context that took the press **owns** the action until its release, which
  goes to it alone; `held_in()` is held *and* owned.
- **Removing** a context drops what it owns: the context now on top does not
  see the rest of that hold and waits for a fresh press. (Getting out of the
  vehicle with the button down never fires the rifle.) **Pushing** one does not
  take a held action from its owner.
- `routed_to(i)` says where `events()[i]` went; 0 is no one. Without any
  contexts nothing changes.

Contexts route; they do not bind. Rebinding stays on the action table.

## With no game: the viewer

When no game frame hook owns the frame (an editor viewport, a scene with no
game code), the player layer runs a plain **viewer**: wheel zooms, right-drag
orbits, middle-drag (or Shift + right-drag) pans, a left click picks the
nearest drawn object (Shift adds or removes it), a left drag band-selects, F
centres on the selection. A game that registers a frame hook replaces all of
it.

## A scene's own bindings

The editor can carry a key scheme on a scene's camera object: a `Controls`
element serialized into `.bscene` XML as an editor-side `<component>` (a JSON
payload in CDATA, alongside the engine's own `<c>` component elements) and
applied to the InputSystem when the editor loads the scene:

```xml
<o name="Camera" pos="0 60000 0" rot="0 0 0 1000" scale="1000">
  <c n="Camera" enabled="1000" player="0" dist="60000" height="60000"/>
  <component type="Controls"><![CDATA[{"controls":{"format":"bliss-controls","version":3,"bindings":[...]}}]]></component>
</o>
```

The scheme is deliberately *not* a registered engine component — it is
variable-length JSON, and engine component fields are fixed-size `i32` (see
`docs/bliss-engine-architecture.md` §6.2). The scene compiler ignores the
element; only the editor reads it. A shipped game binds the project's
defaults, then the player's own rebinds (saved per page by action name).

## Player rebinding in a game

A game's settings screen lists the project's labelled actions and captures
new keys through `world_input_action_*`, `world_input_capture_key` /
`world_input_capture_pad` and `world_input_reset_keys` (`game/world_api.h`); the shell stores the
player's choices and applies them over the defaults. `world_input_bind_code(i, code)` rebinds
WITHOUT a capture (a preset, "swap sticks", a test): the code becomes the action's binding of
its class (pad, or keyboard and mouse; the other class is kept) and is taken off any action that
had it, the capture's own rule. Bindings, the axis settings and the pad tuning below are kept in
the browser per page (`bliss:bindings:` / `bliss:axes:` / `bliss:pad:` + the page's path) and
never in sim state or on the wire, so two peers with different controls stay in lockstep
(`bliss_smoke --input-settings` replays a scene with every setting changed: the same hashes).

## Browser constraints

- **Ctrl+digit is browser-reserved** (Chromium browsers, Edge among them,
  switch tabs and the shortcut cannot be intercepted); a game should not
  default an action to it.
- A wheel-only action is listed but not rebindable.

## Devices: keyboard and mouse, touch, gamepads (2026-10-05)

Three more sources feed the same code-to-action table. Nothing downstream learns which device
pressed a button; a game switches its PRESENTATION on `device()` (`world_input_device`).

| Source | Codes | Notes |
|---|---|---|
| Gamepad (W3C standard mapping, polled by the shell each frame) | `PadA` `PadB` `PadX` `PadY` `PadLB` `PadRB` `PadLT` `PadRT` `PadView` `PadMenu` `PadLS` `PadRS` `PadUp` `PadDown` `PadLeft` `PadRight`; sticks as `PadLStickUp/Down/Left/Right`, `PadRStick*` | radial deadzone 0.2 (the player may tune it: below), direction codes down past 0.35 and up below 0.25; triggers analog; `PadMenu` takes the Escape path in the shell |
| Touch, on a game's virtual control | a stick zone emits the codes it names (normally the pad's stick codes); a button zone presses its ACTION | `touch_zone_set` (input.h); a contact belongs to the zone it started in until it lifts |
| Touch, dragged | none: `touch_drag_x/y`, CSS px over the last frame | a `ZONE_DRAG`; turning a view |
| Touch, tapped | none: `touch_tap(i)`, where and how many ms it rested | a stick or drag zone with `taps`: nothing moves until the finger has travelled 10 px, and one that lifts before that is a tap. `touch_resting` is a finger still down there: preview what a tap would do |
| Touch, free | `TouchPoint` (never `MouseLeft`) | offered to the UI first by the shell; free contacts are listed for a game's gestures (`touch_count`, `touch_at`) |

**A zone and the UI.** A contact goes to a zone first, then to the UI. A zone that fills a part of the screen sets `under_ui`:
it is offered only what the UI declined (`feed_touch_under`), so buttons drawn over it still work. Lay the same drag zone out
twice and a second finger can tap while the first one drags.

**A finger on the UI** (the player page). A press and its release are the UI's, as the mouse's are, and the cursor is where the
finger is. On a scroll viewport or text area with more than it shows, nothing is pressed until the finger lifts where it
landed; moved, it drags the list (`pan`). A text field gets the keyboard as the finger lifts: a phone opens it only then.
`pointer_pressed()` is the world's press from either: the left button, or a finger neither a zone nor the UI took.

**Analog values.** `value(action)` / `value_in(ctx, action)` is how far the action is pushed
(a key is 1). `stick(0|1, &x, &y)` is a stick's raw vector after the deadzone, the largest of
the pads and the virtual sticks.

**The device in use.** `device()` is the last device that did something real: a key, a mouse
that travelled 4 px, a button or the wheel (KBM); a touch (TOUCH); a pad button or a stick past
0.5 (PAD). Stick drift, a jittering mouse and keys typed into a text field never switch it.

## The player's pad tuning (2026-11-28)

How a stick and a trigger FEEL is the player's: settings, not defaults, and with nothing set every
pad behaves exactly as it did before (the default shaping is the old deadzone, operation for
operation). Set through `world_input_set_stick_tuning` / `world_input_set_trigger_tuning`, read
back through `world_input_stick_tuning` / `world_input_trigger_tuning`, kept by the shell, reset
with `world_input_reset_keys` (input.h ▸ THE PLAYER'S PAD TUNING).

| Per stick (0 left, 1 right) | Range, default | What it does |
|---|---|---|
| deadzone | 0..0.9, 0.20 | radial: inside it the stick is centred |
| outer | deadzone+0.05..1, 1 | the throw that counts as fully pushed (worn sticks that never reach the rim) |
| curve | 0.2..5, 1 | the response: the 0..1 magnitude past the deadzone raised to it (2 fine aim, 0.5 eager); the direction is kept |
| sensitivity | 0..20, 1 | this stick's AXIS output only (`PadRStickX`.. — the look), on top of the action's own sensitivity |
| invert X / invert Y | off | this stick's axis output only: a pad's look inverted apart from the mouse's |

Deadzone, outer and curve shape everything the stick produces: its direction codes, `stick()`
and its axes. Sensitivity and invert reach only its axes, so walking and menus are never inverted.

| The triggers | Range, default | What it does |
|---|---|---|
| deadzone | 0..0.9, 0 | a resting trigger's drift: below it 0, above it rescaled to 0..1 |
| press | 0.2..1, 0.5 | where `PadLT` / `PadRT` press; they release 0.15 below it |

`world_input_trigger(0|1)` is a trigger's analog travel after its deadzone, pressed or not (a
throttle, a brake). Bumpers (`PadLB`, `PadRB`) are plain buttons; in the nav layer they are the
tabs.

## The navigation layer: menus on a pad or the arrows

UI navigation is not a gameplay action. It has its own verbs — Up, Down, Left, Right, Accept,
Back, TabPrev, TabNext, Alt1, Alt2, Leave — and its OWN table (project.json `"nav"`, or the
engine's defaults: D-pad and left stick and arrows; A and Enter; B and Backspace; LB/RB and
PageUp/PageDown; X; Y; View).

- Nav verbs are always reported (`nav_pressed`, `nav_held`; directions auto-repeat 380 ms, then
  every 110 ms).
- While the UI HOLDS THE CONTROLLER (`nav_set_active(true)`), the codes the nav table reads stop
  producing actions — the UI eats them, as a focused text field eats keystrokes. Codes it does
  not read still produce actions.
- A press keeps the meaning it had when it went down until it comes up.
- One code binds to at most one action AND at most one nav verb: two layers, not two bindings.

`UiNav` (engine/ui/ui_nav.h) moves focus between stops by the W3C spatial-navigation distance;
UiSystem's hooks (`navigable`, `visible_rect`, `nav_hover`, `activate`, `scroll_into_view`)
make the focus the UI's hover and its click. A game decides which screens are navigable and draws
its own focus ring.

**The D-pad driver** (2026-11-28) does the per-frame part every game writes the same way:
`world_ui_nav_drive(roots, n, wrap)`, once a frame while a screen is open. While the UI holds the
controller it puts the focus on the scope's first stop if it is on none of them, snaps it on
Up/Down/Left/Right (D-pad, left stick, arrows: whatever the nav table says), scrolls it into view,
and clicks it on Accept. Back, the tabs, Alt1/2 and Leave stay the game's (`world_nav_pressed`).
The click is queued in that frame: read `world_ui_poll_event` after the drive, in the same frame,
because the player shell drains what a game's frame leaves. `tests/e2e_gamepad.js` drives a menu,
the tuning and a rebind from a simulated standard-mapping pad in Edge.

## Mouse-look: axes and pointer lock (2026-11-25)

**Axes.** Six codes are MOVED rather than pressed, and bind to actions like any other
(one code, one action): `MouseX` `MouseY` (relative pointer motion, `movementX/Y` — it
keeps counting while the pointer is locked and the cursor stands still) and
`PadLStickX` `PadLStickY` `PadRStickX` `PadRStickY` (a stick's position after the
deadzone, the pads' and the virtual sticks'). `axis(action)` / `world_input_axis(name)`
is the frame's signed amount:

    mouse px x per_count  +  stick position x per_second x frame seconds,
    x the player's sensitivity, negated when inverted

so one `LookX` bound to `MouseX` and `PadRStickX` turns the same camera from either
device at its natural rate. `per_count` / `per_second` are the project's (`project.json`
▸ `"axis"`); sensitivity and invert are the player's (`world_input_set_axis`, kept by
the shell, reset with the keys). An axis presses nothing — no events, nothing in
`held()` — and is routed like a press would be: `axis_in(ctx, action)` is non-zero only
for the context a press of it would reach (a modal menu stops the view turning), and a
stick the nav layer reads goes quiet while the UI holds the controller.

**Pointer lock.** The game ASKS; the shell performs, because only a browser can:

```cpp
if (in->pressed_in(walk, A_FIRE) && !game::world_pointer_locked())
    game::world_pointer_lock(true);          // a click: ask (the lock arrives next frame)
if (game::world_pointer_lock_lost())
    open_pause_menu();                       // Escape, a tab switch, a blur, a refusal
yaw   += game::world_input_axis("LookX");    // degrees, per the project's scale
pitch += game::world_input_axis("LookY");
// leaving the game for a menu: game::world_pointer_lock(false)
```

- Both shells (`game.html`, and `editor.html` for Play mode and every built game)
  check the request once a frame, after the frame, and ask the browser for raw input
  (`unadjustedMovement`) where it has it.
- A browser grants a lock only just after the player pressed something. A lock that
  ends WITHOUT THE GAME ASKING clears the request and is `world_pointer_lock_lost()`
  for one frame; after the player ended one, the shell waits for their next press
  before granting a request again, so a game that keeps asking does not spin on
  refusals.
- Locked, the cursor is hidden and stands still, and a click is the game's: the UI's
  first refusal on the pointer and the wheel is skipped. Escape under a lock is the
  lock's — the game's escape handler is not offered it (it would pause twice).
- In the editor, the first Escape in Play frees the pointer and the second stops;
  Stop drops the game's request.
- Losing focus (`blur`) releases every held input and the motion that had not been
  read yet.

**The camera is the game's.** Axes say how far the player pushed; what turns is up to
game code (usually a yaw and a pitch it keeps, applied in `on_frame`, since a view is
presentation). Each client looks through its own camera: a `Camera` component's `player`
field says whose it is (`world_camera_for_player(world_local_player())`), and its lens
(`fov`, `near`, `far`) is outside the tick hash, so peers may differ
(`world_camera_set_lens`, `world_camera_set_clip`; `project.json` ▸ Camera).
`tests/e2e_pointer_lock.js` covers the lock and the axes in both shells.

## Contexts: one addition

`context_raise(c)` puts a live context on top, keeping its claims and holds (a navigation context
must stay above screens that come and go).
