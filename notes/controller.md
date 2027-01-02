# Controller and input

Connecting a controller while the game runs is done (2027-01-01, `src/input/hotplug.cpp`), prompts that follow the device used last
too (2027-01-02, `ButtonPrompts=auto`). Still wanted: other buttons for the actions. Addresses are Steam's; "seen" means in the game (GOG), everything else was read in code.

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
* **By last device:** done with `ButtonPrompts=auto`, see "Button icons" in `config.md`. The game makes the text only when a hint is written (seen), so we write it again. It knows how long each device has been idle.
* 0x602372 (in 0x6021A0) asks 0x528F00 as well: very likely what greys out "Xbox 360 Controller" in the Controls options (code only).
* That page says "LT / LT" for Talk and "RT / RT" for Block: LB and RB have the characters of LT and RT (table 0xD29F6C). Its font "Eng Input 28" has no other pictures for them: U+0118 and 0119, the shoulder buttons in
  "Eng PC 32", are letters there (tried, seen), and its texture has no free place. It would need a new layout of the texture, so it stays as in the game.
* The menus read input by themselves (`Menu_ReadInput` 0xAB8E40).

## The consoles' controller view (2027-01-01, `controllerview.cpp`)
The consoles show a picture of the controller with a label at each button in the Controls options, the PC lists instead. **The PC still has the picture, its place on the page, and the label texts; its code hides the
picture, and the code that writes the labels is missing.** With `[Controller] ControllerView=1` the loader shows it. What follows up to "How it is shown" was read in files and code. The PS3's code was not looked at, only its data. 360 addresses are those of the disc's exe; the title update has the two label functions as well (0x82641F5C, 0x82691424 are in them).

* **Picture:** `XboxController_Map` (9ADFC020, 512 x 256, DXT3) in Game Bootstrap of `DataPC.forge`, Steam and GOG. Decoded, it shows the same as the 360's: a 360 controller with lines from the buttons to where the labels go.
  The PS3 has that one too, and its own `PS3_controller_Map` (24A08047) with the same size, which the PC lacks.
* **Layout:** `MagmaCommon_MGB` draws it in two areas, the same on all three. The picture has the neutral name 3003539C there; the list of pictures makes it `XboxController` on PC and 360, `PS3_controller` on PS3.
  * DB70192E: the picture and 10 texts. It is in the element 03AF654A of the page `P_OptionsControls` (DD747169), in `MagmaPregame_MGB` and `MagmaInGame_MGB`. On the PC its y was moved by 120 to 130, as the page is 960 lines high instead of 720.
  * 4668C451: the same with 10 more small images (20 to a side from the centre, very likely the button icons). It is on a page of its own, AE622DF1, with the title "XBOX 360 controler". No other object of Game Bootstrap has that
    page's crc, nor does the code of the 360 or the PC, so it is very likely unused on the consoles too.
* **360 code:** opening the page (0x82623620 in the main menu, very likely 0x8266D730 in the game) calls 0x8261BBE8 or 0x82666730, which looks up 03AF654A and writes its texts:

  | Text element | Text | Id in `LocMagmaPregame` |
  |---|---|---|
  | BCEEB389, 5D2A0586 | Block/Gripfall/Drop | 37DFE97A |
  | 875AE3A7, 89816B95 | Talk | 36E06AD5 |
  | 1E53B21D | Move Prince | CCBBF1AD |
  | F7301728 | Move camera | B93AF375 |
  | 6954828B | Map | B1092990 |
  | CBE9831F | Menu | EAF54798 |
  | FE865B03 | Elika | B1915DAB |
  | 6E394692 | Use/Lift Attack | 986A8B01 |
  | 193E7604 | Jump | 30437B1D |
  | 803727BE | Attack | 246A6AEB |

  5D2A0586 and 89816B95 are not in the area DB70192E, so they write nothing there.
* **PC code:**
  * The handlers of the page (`PreGameControlsMenuHandler_m` 0x6DEFA0, `ControlsMenuHandler_m` from 0x7049F1 on) make a list of options and two pages of the class with 0x5ED5A0 and 0x613AB0 (constructor 0x5EB1B0), one for the keyboard, one
    for the controller. The consoles' layout has one contained page (7A02E2C3) there, the PC's a second one (CB78C2B4).
  * The list of options gets a table (0xD592C0, in the game 0xD5DD98). Its entries from the 11th on are elements that 0x59FBF0 hides: 1DD67564, 36B39AA3, and **03AF654A, the picture**. It clears bit 1 of the element's +0x20; that means
    "hidden" (seen: setting it shows the picture).
  * None of the crcs of the text elements is in the exe, except 5D2A0586, which other code uses. The ids of the texts are still there as a table (0xDFF2C8, in the game 0xE5D298), but no code refers to them. The texts themselves are in the PC's `LocMagmaPregame_MGB`.
* **The classes** `ControlSchemeImageMenuEvent`, `ControlSchemeTextMenuEvent` and the names `ControlSchemeButton_*` are in the exe of the PC and the 360, but Game Bootstrap has no object of these classes on any of the three: no lead.
* No text "Controller view" was found in `LocMagmaPregame_MGB` (first language only); "List view" and "Tree view" are there.

**How it is shown:**

* The contained page with the list has a background of its own that covers `P_OptionsControls`: with the list hidden and the picture shown there was only an empty page (seen). So the whole contained page is hidden (the element at +0x14 of the
  page object), and the picture is shown on `P_OptionsControls`, whose title "Controls" stays. Input, such as going back, still goes to the hidden page. Closing it (0x5EB2F0) hides the picture.
* The labels are written with 0xC3CAC0 (area, crc, {domain, id}), the PC's version of the 360's 0x82A160D8. The texts of the main menu are used in the game as well: the in-game ones are the same in the first language, and the page shows them there (seen).
* **PlayStation picture:** the PC and the 360 have the labels in the same places in all layouts, the PS3 has them up to 26 units beside that, with one set of differences for English and one for the other languages. They are added when `MagmaCommon_MGB` is
  loaded (the hook of `gametitle.cpp`), if the pack has a `controller_ps.png` that can be read and no `controller.png`, which goes first.
* **Menu item with the PlayStation picture:** the game has no text for it, not even on the PS3 (searched in the `Loc...` objects of Game Bootstrap of all three). So "Xbox 360", with its TM or (R), is replaced by "PlayStation" in the text that
  the game finds for the key BAEF29D8, 2060B165 (hook of 0x4E94A0, shared with `loc.cpp`; in memory only). The rest stays, so it works in any language and with translations by fans, as long as they write "Xbox 360"; otherwise the text stays. Seen (GOG):
  "PlayStation Controller", "Mando de PlayStation", "Manette PlayStation", main menu and pause menu. Without the Epilogue's files only the log was checked (text replaced, page opened, exit code 0). The title is left alone: as the title "PlayStation Controller" is wider than the panel (seen).
* **Moved up:** the consoles have the options above the picture on the same page, so it sits in the lower half (the PC's page has the same place: y 130 instead of 10, as everything on it is 120 lower). We hide the options, so the picture goes up by 60
  units, about to the middle between the title and the bottom. The element has a place for each step of the page's animations (3 to 6), all are moved when the layouts are loaded; changing only the first did nothing (seen).
* **Seen** (GOG, stand-in controller, exit code 0): main menu with the game's picture and the PlayStation one, in English and French; pause menu in the canyon with the game's picture; going back with B, Escape, and a click; the keyboard's page
  unchanged; together with `GhostsFromThePast`; the `Xbox` pack, and own packs with a 1024 x 512 `controller.png`, with both files, and with a broken `controller_ps.png` (the game's picture and its label places stay); with 0 the list as before. **Not tested:** Steam, Ubisoft Connect, a real controller, the other languages.
* The labels are fixed: they would be wrong once buttons can be reassigned.

## Testing without a controller
Put an own 32-bit `xinput1_3.dll` next to the game's exe. The game imports three functions by number: 2 XInputGetState, 3 XInputSetState, 4 XInputGetCapabilities. One slot reports a controller at times taken
from an environment variable and presses one button after the other, everything else returns 1167 (not connected). `UNSEALED_TEST_ACTIONS=1` logs the game's actions and whether it sees a controller.
