# Controller and input

Connecting a controller while the game runs is done (2027-01-01, `src/input/hotplug.cpp`). Still wanted: prompts
that follow the device used last, other buttons for the actions. Addresses are Steam's; "seen" means in the game (GOG), everything else was read in code.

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
Our own fix, always on. Without it a controller that appears after the start is read by the game, but no action ever arrives (seen).

* **The lowest layer already handles it:** 0x4FAE90 calls XInputGetState for all four slots every frame, marks a new controller connected (+0xE0 of its 0xE0 bytes), and lists it with the other devices:
  [[0xF0E804]+4] = the list, 0x4EC930 their number, 0x4EC980 the id of one (controllers: 10001 to 10004 by slot). Nothing is called while [0xF33374]+0xC1 is 0; that this means "window not active" is a guess.
* **Missing was the step after that:** 0x879260 runs once, at the start. For each device it goes through the ten tables at 0xE8FB20 ({map 0 or 1, codes of the device, 24 buttons}; 0xD721A8 and 0xD728B0 are the ones of
  the controller, with the same assignments) and calls 0x840030(device, map, table, input manager) for those that fit. That writes the buttons into the map and adds the device to it and to the players who use it.
* **The fix** does the same after each update of the input for every connected controller that is not in the device list of a map (0x5255F0 finds the map). One that was there from the start is in it already.
* **The page Controls > Xbox 360 Controller** had an empty column for a late controller (seen): the game copies the controller's buttons into the page (0x613AB0, list at +0x54) and writes the texts of the rows
  (0x5CE000) only when the menu is loaded. We do both again when the page is opened (0x5ED5A0). Seen on GOG: the same list with a controller connected at the title as with one from the start.
  The page is a list in the PC game anyway, also without our settings (seen); the keyboard's page is the same class, +0x48 = 1.
* A map keeps a device that is unplugged, so a controller that comes back to the same slot needs nothing. Its held buttons are let go at once, and 0x528F00 (for the prompts) says no until it is back.
* Saving the controls page makes map 1 anew with the devices connected at that moment (0x878EE0, 0x8738B0). One that comes back later is then missing in map 1 only, which the fix covers. Read in code, not tried.
* **Seen** (GOG, stand-in controller): plugged in during the game, jump, sword, Elika, talk, guard, and d-pad arrive; unplugged with A and the stick held, both let go; plugged in again, works. Plugged in at the title
  in slot 2 and nothing else pressed: gets from "Press any key" into a loading game. There from the start: nothing assigned twice.
  A second one that joins a late first one works too, also after the first is unplugged.
* **Steam, tried by the user in the main menu (2027-01-01):** an Xbox controller or a Steam Controller connected later works, both connected before the start work.
* **Known limit, Steam hides the second controller (2027-01-01, three runs by the user):** with the Steam Controller connected later, an Xbox controller connected after it does nothing, also after the Steam Controller is off.
  Measured with a diagnostic build that asked three times a second: Steam redirects XInputGetState in `xinput1_3.dll` and `xinput1_4.dll` (jump at the start of the function). Both said "not connected" for the Xbox controller all
  the time, while an own copy of `xinput1_4.dll` under another name, which Steam leaves alone, had it in slot 0 with its buttons. Steam's `controller.txt` moves the Steam Controller from slot 0 to 1 at that moment;
  in the game it stayed in slot 0. 
  **Steam Input decides it (tried by the user):** once a Steam Controller has been connected, the Xbox controller works with Steam Input enabled for it, and stops when that is switched back to "Using the game's
  built-in support". Guess, fits the measurement: with the Steam Controller Steam Input takes over the redirected functions for the rest of the run, and then only its own devices get through, also after the Steam Controller is off.
  Not worked around: reading the own copy as well would show a controller twice whenever Steam gives the game a virtual one for it. Way out for players: enable Steam Input for the Xbox controller, or start the game with both connected.
* **GOG, started without Steam, tried by the user (2027-01-01):** an Xbox controller connected after the Steam Controller works, and again after it was off and on (slot 0 in both logs). The Steam Controller never
  shows up as an XInput controller there; its buttons worked, its sticks with Steam open but probably not with Steam closed, and "Xbox 360 Controller" in the Controls options is greyed out. Windows lists it as a keyboard and a mouse, so it very likely arrives as keys and mouse, with Steam open through Steam's desktop layout.
* `unsealed.log` has "controller slot N: connected / first button / gone", which is what the game was told.
* Reported empty slots of Steam's virtual controllers: see "Controller not recognised" in `config.md`.

## Prompts
* **Action icons (jump, sword ..):** pictures `PC_button_a_Map` and so on in Game Bootstrap of `DataPC.forge`, 64 x 64 DXT1: a jump, b gauntlet, x sword, y Elika, and the shoulder buttons, triggers, sticks, start and
  select. The page layouts `MagmaHUD_MGB` (the prompts of the quick-time events) and `MagmaCommon_MGB` refer to them; the exe knows neither their names nor ids, so they do not depend on the controller.
  The same file has `Xbox_button_a_Map` .. (A, B, X, Y, LB, RB, LT, RT, LS, RS; 64 x 64 DXT5) and seven `PS3_*`. `ButtonPrompts` puts the buttons in place of the `PC_*` pictures ("Button icons" in `config.md`); the combo list uses them too.
* 0x879670 writes the text of an action: it goes through the current list and then, if 0x528F00 finds a controller among the player's devices, through the controller's table, and joins the names with " / " in
  "[SPACE / (A)]". The table 0xD74BD8 (12 bytes: character in the text, action, flag) says which icon character is which action.
* **Only the controller:** done with `ButtonPrompts` ("Button icons" in `config.md`): the text goes without the keys while 0x528F00 is true.
* **By last device:** the text is made when a prompt is written. One that is already on the screen is not written again (seen), so only the next one could follow, or we would have to write it again. The device used last has to be noted by us.
* 0x602372 (in 0x6021A0) asks 0x528F00 as well: very likely what greys out "Xbox 360 Controller" in the Controls options (code only).
* That page says "LT / LT" for Talk and "RT / RT" for Block: LB and RB have the characters of LT and RT (table 0xD29F6C). Its font "Eng Input 28" has no other pictures for them: U+0118 and 0119, the shoulder buttons in
  "Eng PC 32", are letters there (tried, seen), and its texture has no free place. It would need a new layout of the texture, so it stays as in the game.
* The menus read input by themselves (`Menu_ReadInput` 0xAB8E40).

## Testing without a controller
Put an own 32-bit `xinput1_3.dll` next to the game's exe. The game imports three functions by number: 2 XInputGetState, 3 XInputSetState, 4 XInputGetCapabilities. One slot reports a controller at times taken
from an environment variable and presses one button after the other, everything else returns 1167 (not connected). `UNSEALED_TEST_ACTIONS=1` logs the game's actions and whether it sees a controller.
