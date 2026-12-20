# Playing by touch

The game on a phone or tablet. Touch mode switches on at the first touch and off at the first key, mouse or pad input, at any
moment. Keyboard, mouse and pad are not changed by it.

## The controls

| On the screen | Does |
|---|---|
| Drag, right half | turns the view |
| Drag, left half | walks: a stick appears where the thumb lands; pushed to its edge, runs |
| Tap anywhere | a click on the thing **under the finger**: take the book, shelve into that gap, open the door, light the lamp |
| Tap an empty place, a book in hand | puts the book down there, when it is in reach |
| Finger held still | nothing |
| Tap a key in the prompt or the held thing's pill | does what that key does (read, examine, drop, mark); a finger's target is at least 44 px each way, and the mouse's keys read Tap and Cast |
| Round buttons, bottom right | crouch (on / off), cast; while something is held, turn it |
| The menu buttons, top left | as now, large enough for a finger |

- A finger that moves less than 10 px and lifts within 300 ms is a tap; held longer it does nothing. This works on both halves, also
  while the other thumb walks or looks.
- There is no crosshair dot. With no finger down the middle of the view still says what it is on, so the prompt for a door walked
  up to is there to be tapped, and the pale book in the gap has its colour.
- The game is played with the phone on its side. Held upright, it asks to be turned.
- A tap has the crosshair's reach and line of sight and sends the same commands a click does. Saves, co-op and replays see no
  difference.

## What each action becomes

| Action | By touch |
|---|---|
| Walk, step, look | the two halves |
| Sprint | the stick at its edge |
| Grab | tap |
| Read, Drop, Rotate, PageNext / Prev, Pin | the prompt's buttons; pages also by a tap on the page's left or right half |
| Crouch, Cast | round buttons |
| NextSpell | tap the spell's chip |
| Bag, Crafting, Upgrade, Journal, RunPanel, Pause | the menu buttons |
| Hint | a button in the journal |
| SkipText, StopVoice | tap the card, tap the caption |
| HoldDistance, RotateBack, LookDrag, Replay, NewRun and the developer's keys | none |
| QuickSave, ExportSave, ImportSave, HostCoop | the pause card's rows |

## What stood in the way (read from the code)

1. A touch in play reaches the game only as `TouchPoint`, which no action uses, and no touch zones are laid out: so nothing walks,
   looks or takes. In menus the UI answers a touch itself.
2. The look reads the mouse's motion and the pad's stick; a touch is neither.
3. The hands aim only along the middle of the view.
4. An iPhone has no pointer lock. The request is refused and "Click to look around" follows.
5. The canvases are `100vh` high and drawn at `innerHeight`. Where a browser's toolbar makes these differ, the picture is
   stretched and a touch lands beside what it points at. To be confirmed on a phone.
6. Sound is started by `pointerdown`, which for a finger is not a gesture a browser accepts; lifting it is.
7. A text field takes the focus on `pointerdown` too, so a phone's keyboard may not open.
8. The HUD is drawn for 1920 x 1080 and scaled to fit: on a phone 390 px high, 20 px text is about 7 px and a menu button under
   20 px. Text needs 12 px or more there, a button 44 px.
9. Closing a card by a click beside it listens for the mouse's button only.

A phone or tablet already starts on the Low graphics preset.
