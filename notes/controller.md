# Controller and input

Groundwork for better controller support, 2026-12-31. Nothing of it is built yet, except the icons (`config.md`, "Button icons"). Wanted: connecting a controller while the game runs, prompts for the
controller only, prompts that follow the device used last, other buttons for the actions. Addresses are Steam's; "seen" means in the game (GOG), everything else was read in code.

## Actions and default buttons
The game asks for actions, not for buttons: `Input_Held` (0x5287B0), `Input_Pressed` (0x528800), `Input_Released` (0x528860), `Input_Axis` (0x528760). They take a small device object whose +0x10 is the
player (0 to 3) and the action. Player 0 has keyboard, mouse and the first controller together. Seen, with a stand-in controller and real keys and mouse buttons:

| Action | Controller | Keyboard, mouse | Use |
|---|---|---|---|
| 0 | A | Space | jump |
| 1 | X | left button | sword |
| 2 | Y | E | Elika |
| 3 | B | R | gauntlet (from playing, not checked) |
| 4, 5, 6, 7 | d-pad down, left, up, right | - | |
| 8, 9 | Back, Start | Tab, Esc | |
| 10, 11 | LT, LB | T (both) | talk |
| 12, 13 | RT, RB | right button (both) | guard, slide down a wall |
| 14, 15 | left stick, right stick pressed | - | |
| 16, 17 | left stick x, y | A/D, W/S | 1 = right, forward; only from `Input_Axis` (keyboard seen, stick not) |

`Input_Axis` gives 0 for mouse buttons, so ask for buttons with `Input_Held`.

## Where the buttons are assigned
* **Current list:** [0xF382FC]+0x10 is an array {entries, count & 0x3fff}, 0x38 bytes per entry: +0 the button (low byte = key or button number, bits 24 to 27 = device type, 2 = controller), +4 the
  device's GUID as text, +0x34 the action (low byte; 0x4xx = button, 0 to 0x3xx = the directions of the sticks). Seen: 25 entries, only keyboard and mouse, the same with a controller connected from the start.
  Action 9 has two keys, Esc and Pause (scan code 0xC5).
* **Controller:** a fixed table in the exe, 0xD721B0, 24 entries of the same form without GUID. Its buttons 0 to 0xF are d-pad up, down, left, right, Start, Back, left and right stick, LB, RB, A, B, X, Y, LT, RT.
  Its assignments are those seen above. 0x85DA60 looks for the first controller (device type 2) and appends a copy of the table for it to a list; without a controller it does nothing. Callers: 0x5ED5A0, 0x613B41
  and the prompt text 0x879670.
* **Own buttons:** changing the table's actions before it is first copied should be enough for the game and the prompts, because both use it. Not tried. Moving a stick or a trigger to a button is another matter.

## Connecting a controller later
* **Seen:** a controller that is there at the start works, and the check for prompts (below) turns true 0.3 s after the first frame. One that appears 15 s after the start is read by the game (it asks for its state all
  the time), but no action ever arrives and the check stays false.
* The lowest layer already handles it: 0x4FAE90 calls XInputGetState for all four slots every frame. A new one gets XInputGetCapabilities, is marked connected (+0xE0 of its 0xE0 bytes) and is reported to a listener
  (slot 8; slot 4 = gone).
* **Missing is the step after that:** the player has a list of devices (player +0x584, 8 bytes each: id, on; count +0x588), which the controller does not get into, nor the assignments of 0x85DA60. What the listener does
  with the report was not followed.
* **Where to start:** the callers of 0x85DA60 (0x5ED5A0, 0x613B41) and 0x530F50 / 0x531040, which give an action a button and add the device to the player (0x530E70). Idea, not tried: do for a new controller what
  0x5ED5A0 does at the start. Reported empty slots of Steam's virtual controllers are a trap: see "Controller not recognised" in `config.md`, the menu seems to take the first connected one.
* No calls are made while [0xF33374]+0xC1 is 0; that this means "window not active" is a guess.

## Prompts
* 0x879670 writes the text of an action: it goes through the current list and then, if 0x528F00 finds a controller among the player's devices, through the controller's table, and joins the names with " / " in
  "[SPACE / (A)]". The table 0xD74BD8 (12 bytes: character in the text, action, flag) says which icon character is which action.
* **Only the controller:** leave out the entries that are not of type 2 while 0x528F00 is true. That is the one place where both halves are put together.
* **By last device:** the text is made when a prompt is written. Whether one that is already on the screen is written again is not known; that decides how hard this is. The device used last has to be noted by us.
* 0x602372 (in 0x6021A0) asks 0x528F00 as well, not looked at: it may be the page with the controls.
* The menus read input by themselves (`Menu_ReadInput` 0xAB8E40).

## Testing without a controller
Put an own 32-bit `xinput1_3.dll` next to the game's exe. The game imports three functions by number: 2 XInputGetState, 3 XInputSetState, 4 XInputGetCapabilities. Slot 0 reports a controller after a time taken
from an environment variable and presses one button after the other, everything else returns 1167 (not connected). Not tested: a real controller, Steam (its
input layer hooks XInput), more than one controller.
