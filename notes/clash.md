# Clash event (King fight) - research notes (started 2026-12-21)

## What the fight needs
* Ballroom fight = 3 arenas: `DLC11_DualArena_001/002/003` (c31249c0/d0/d2), King spawners `DLC11_Spawner_MorningKing_00n`,
  scenes `DLC_11_SCE_MK_Fight_Part1/2/3`, cutscenes `fall_to_2nd_arena`, `fall_to_3rd_arena`, `win_struggle_partA/B`.
* Elika: "Your sword won't harm him!" then "Use the ledge!" (user's run-8 log).
* Part1 scene ends arena 1 with a `GraphRuleConditionClip` = `PopStateRuleCondition` + `StruggleIngredientcondition`
  (object da988ba5, ingredient type 2). `IngredientProjectionType`: 0 NONE, 1 Wall, 2 Ledge, 3 Goo, 4 Breakable.
  So arena 1 is won by projecting the King onto the ledge (ledge struggle). All these classes are native on PC.

## Title-update data (King: `DuelPackAddon_MourningKing` b6d0435a, DLCWorld and lod ACT_King_Cor)
Decoder: scratch script based on `tools/dlcspec.py` (`duel_pack_addon_tail`).
* ChargeAction (DuelPackAddon+1836): 19 DuelActions; the King fills [0] b7394039, [12] b739403f, [14] b739402f, [15] b739403b,
  [16..18] b7394040..42 (actions of ActionBlock b6d04434 "MourningKing_ActionKit"). Two float arrays
  {0.267,0.267,0.4,0.4} and {0.267,0.133,0.4,0.433}; 7 params 0.25, 0.5, 6.25, 3, 0.5, 1.5, 2;
  AttackByEnemy: NPC subtype 13 -> DuelComplexAttackData bf42dcde (inside the DuelPack part).
* Struggle lists (+2740, +2760): list0 {IPT 2, IPT 1} -> action e940c01f; list1 {IPT 1, IPT 2} -> e6098637.
  No TU code reading these lists was found (only ctor/dtor/clone/Serialize/resolve touch +0xab4/+0xac8).

## Title-update code
* Enums (TU values): DUELCOMPLEXATTACK_Clash = 6; DuelEventType_WonClash = 0x47, RequestClash = 0x48;
  DuelDamageType_Clash = 0x11; CGST_ComplexCharge_Instigator 0x137, _Defender 0x138, _Start 0x139, _Stop 0x13a,
  _Sprint 0x13b, _Stunned 0x13c; LastContext_Clash 0x15.
* 0x82720950 (modified, disc 0x826eecd0): end of a complex attack; if its data type (+0x338 -> +0x70) is 6 and the winner is the
  actor at +0x6c, sends DuelEvent 0x47 (WonClash) to that actor.
* 0x82706848 (new): toggles a flag (+0x48); when set, sends DuelEvent 0x48 (RequestClash, i=2) to [duel mgr 82e09510]+0x3b0's
  object and starts a timer (30000 * param). Probably the Prince's sprint. Other senders of 0x48: 0x8270a648, 0x8270b7a8,
  0x82739e20, 0x8273f5b0, 0x82746980, 0x827f45f0.
* 0x82804e20 (new, vtable 0x8205e520 slot 75): builds a state machine; registers callbacks 0x827edcb8, 0x827eddb0 (plays
  ChargeAction actions 10/11/12/13 and 0x1fc), 0x827fce98, 0x827fd370, 0x827fd638 (read ChargeAction params +0x2e0..+0x2f4).
  They call 0x82635088(graph mgr [82e03114], entity+0xc4, 0x96, CGST 0x137..0x13a). 0x82805178 (vtable 0x8205e038 slot 73).
* Cluster 0x827e0000-0x82830000: 110 new/modified functions, 33 KB.

## Test recipe (Steam, copy of the user's save)
* Save: `out/pctest/user_run8_20261221/2026-12-21 22h48m23s Ballroom.PoPSavedGame` -> only file in `out/pctest/docs/Prince of Persia/Save`.
* Menu timing drifts (title screen 13-37 s), so click "Load game" every 1.5 s, then the row and Select:
  `C=$(python -c "print(';'.join('%g:0.5,0.553'%(10+1.5*i) for i in range(24))+';47:0.2,0.465;49:0.86,0.873')")`
  `REPOP_MANUAL_MENU=1 REPOP_TEST_DUELLOG=1 REPOP_TEST_TELEPORT="5:@c31249ff" python tools/pctest.py dlc 200 --docs out/pctest/docs --clicks "$C"`
* `REPOP_TEST_TELEPORT` accepts `seconds:@ENTITYID` (new): c31249ff = `DLC11_TRG_FightIntro_CIN` starts the fight
  (King health 5000/5000, attacks logged with REPOP_TEST_DUELLOG).

## The user's account of the fight (2026-12-21) - changes the target
* Xbox: when the King is near the ledge, a button-mash sequence starts in which the Prince's and the King's swords clash; passing it
  kicks the King off the ledge. Sprinting into him may not be required ("it would make it a lot easier").
* PC today: getting the King close to the ledge gives an attack by the King that downs the Prince at once, as if the button mashing
  had failed, and no QTE prompt is ever shown.
* So the first thing to port is the ledge struggle with the King, not the sprint/charge. Lead: the King's TU struggle lists in
  DuelPackAddon (+2740/+2760: IPT_Ledge/IPT_Wall -> actions e940c01f / e6098637) are opaque on PC, so the PC engine finds no
  struggle action for the ledge and falls back to a failed struggle. Check first: what the PC code does when the King is projected
  onto the ledge (DuelSubState_ProjectedOnIngredient, StruggleAction lookup in the DuelPack, DuelEventType_LedgeStruggleDefeat),
  with REPOP_TEST_DUELLOG on the Ballroom save; then how the TU picks a struggle action (not found yet by offset scans: look for
  code reaching the lists through StruggleActionAddon vtable 0x82056e60 or slot 8 resolve, 0x826dd870 -> element vtbl+0x20).
* The sprint/charge clash (states CGST_ComplexCharge_*) stays as a second step.

## Ledge struggle: result (2026-12-22, `src_pc/struggle.cpp`, `src_pc/actions.cpp`)
* **Cause of "downed at once, no prompt":** `Struggle_Init` (PC 0x6935C0, TU 825F91B8) asks the struggle data whether this enemy needs
  Elika (0x7DF320). Without her the Prince's strength (+0x60) is set to 0, so the struggle is lost at once. The TU skips the check when the
  arena's `EnemySpawnEvent` has f[3] set (TU duel manager +0xba6).
* `EnemySpawnEvent` flags = TU duel manager +0xba3..+0xba8: f0/f1 enemy spawning (duel.cpp), f2 +0xba5 the King asks for a clash when the
  fight starts (82746980, see clash.cpp), f3 +0xba6 ledge struggle as above, f4 +0xba7 only used together with a new TU field of complex
  attacks (82720b20, belongs to the clash), f5 +0xba8 enemy counts as immune in the three weak-state checks (all callers of PC 0x7DF010).
  Ballroom: arena 1 = 0 0 0 1 1 1; arena 2 = 0 0 1 0 68 45 (hex; the 360 file has these stray bytes, the TU tests "not 0"); arena 3 = 0 0 0 0 69 6e.
* **Struggle lists** (this answers the open question above): 826ec310 (+2740, actor +0xc of the struggle = the pushing side) and 826ec360
  (+2760, actor +0x10), only called from the struggle start 826354B0 (PC 0x6BC200) when f3 is set and Elika takes no part. Element = {type, DuelAction};
  the Prince's lists have an alternate for NPC subtype 13 (King, 0x12 counts as 13): e6098639.
* These are *action ids* inside `ActionBlock`s, not objects. `DLCBehaviorAddon` (opaque on PC) names a pack and blocks per character:
  Prince b6d04430, Hunter b6d04432, BigDefense b6d04433, King b6d04434, MonsterX b6d04435. The TU adds the blocks to the action kits. On PC they were
  dropped after loading; now they are held with the DLC world and `ActionKit::Find` (0xA22A50) falls back to them.
* Struggle object layout: header comment of `struggle.cpp`. Outcomes: the King pushes the Prince and he wins the mash -> he only breaks free;
  the Prince pushes the King onto the ledge and wins -> arena 1 ends and arena 2 is set up.
* Not ported: `DLCBehaviorAddon`'s other fields. The f1 case in 825F9E40 / 82635B30: see "Shape-shifting".

## Struggle test recipe
The mod must not be installed in the game folder (`tools/install_pc.py uninstall`), only the Ballroom save in `out/pctest/docs`. Menu clicks as above, plus
`REPOP_TEST_LEDGE="1038,42.3,0,3,1050,-1.8"` (King pinned at the ledge, Prince pushes; `"1036,42.3,0,3.5,1050,2.2"` = the King pushes),
`--combo "80-150:L L 0x10 L 0x10 L L L" --mash "L*0.05" --shoton "struggle start" --until "arena entity c31249d0|AV at"`. Takes 90-130 s, mostly the menu.
Arena 2 (tested 2026-12-22): append `;1061.5,42.2,0,3,1100,-1.8` to REPOP_TEST_LEDGE and stop at `arena entity c31249d2`. Elika is there, so the normal
code runs (flag3 0, Elika takes part); winning ends arena 2 and sets up arena 3 (c31249d2). Arena 3 itself has not been played yet.

**User's 9th play-through (2026-12-22, Steam):** won all three arenas and finished the Epilogue to the credits. Not tested by the user: the earlier fights
with this build (the DLC action blocks are now reachable there too). Logs: `out/pctest/user_run9_20261222`.

## Sprint clash: result (2026-12-22, `src_pc/clash.cpp`, branch `epilogue-clash`)
* **How to play it:** stand still (no direction, no guard), more than 6.25 m from the enemy: evade with the jump button (Space / A), press
  again within 0.267 s, then keep tapping (at least every 0.25 s). At 6.25 m the enemy's clash attack (quick-time event) starts.
* **Interaction:** TU type 0x10. The PC factory does not know it, so it gets an object of type 4 with a vtable of ours; the states
  (waiting, start, sprint, stop, over) run from `ClashTick`. Repeating an action needs 1 as the last argument of Action_Play.
* **After the contact:** the clash attack is set on the enemy's selector and both get "next stance" 2, which the PC does not know:
  `StanceHook` turns it into the complex-attack state. `DuelPack_FindDefence` falls back to the addon pack b6d041ae for the Prince (else crash 0x7EA952).
* **Stun:** if the Prince wins, the enemy plays ChargeAction [18] through interface slot 0x12c. The goal (0x81E7C0) starts the next attack in
  the frame in which the lost one ends, through slot 0x4c (message 3, not slot 0x14), so the stun replaces that call (vtable patch).
  The state machine sends messages at once (0x848560) and refuses them in the wrong state (0x8484C0 returns 2 = accepted).
* **AI settings** (DLCBehaviorAddon {dist, delay, chance} per difficulty): b6d04081 Hunter, 82 BigDefense, **83 King, 84 MonsterX**.
* **Tested:** King, arena 1. Steam: charge, stop without tapping, forced enemy charge, a charge by the normal AI (no test switch; the Prince
  lost), Prince wins -> stun. GOG: real key taps, the Prince won and could hit the stunned King.
* **Not tested:** arena 2 (f2: charge at once), Hunter / BigDefense / MonsterX, a gamepad, a full play-through with it.
* **Ported later:** the rest of the clash, see "The remaining parts" at the end.
* **Test:** `REPOP_TEST_CLASH=` one letter per charge: p Prince charges, s same without tapping, e enemy charges, k nothing (real keys), w = p and the
  quick-time event is answered. With `REPOP_TEST_TELEPORT="5:@c31249ff" REPOP_TEST_LEDGE="1036,42.3,0,8,1050,-17" REPOP_TEST_DUELLOG=1 REPOP_MANUAL_MENU=1`:
  `pctest.py dlc 105 --noini --docs out/pctest/docs_clash --clicks "32:0.47,0.645" --press "19:0x0D,22:0x28,22.6:0x28,23.2:0x28,24:0x0D,28.5:0x0D,40:0x0D"`
  (Bonus content -> Epilogue -> Load game); real keys: `--combo "60-105:-" --mash "0x20*0.05" --mashall`. 30-60 s of it is the menu.
* `tools/x360lift.py [--disc] ADDR...` prints 360 functions as pseudo code.

## When the enemy charges (2026-12-23, after the user's report "going too far always triggers a clash")
* The first version charged from `ClashTick` whenever distance and guard allowed it. The TU does it inside the attack goal (82739E20, PC
  `DuelGoal_TryAttack` 0x81E7C0): only when the goal runs, did not attack, its cooldown (+0x4f0) is over, the Prince is attackable and out
  of attack range; then `delay` s, then a roll of `chance` per frame gives the wish; the charge starts when also distance > `dist`, not
  guarding, free line. Now a detour of that function. King, level 1..4 {dist, delay, chance}: {5,20,.25} {6,8,.25} {6,2.5,.5} {6,2,1}.
* The goal's update (TU 8273E540, PC 0x824440) returns before the attack while a phase change runs (+0x630): no charge then.
* **Clash stun:** nothing in the TU keeps the enemy from charging out of it. State 0x19 has only a transition for message 7, its parent accepts
  message 0 (interaction) with a condition that is always true (826CB640); the may-charge check 826DDF20 (slot 0x1b4) tests guard and running
  interactions only. So at level 4 the King charges 2.5-3.6 s after the stun began if the Prince is 6 m away by then (see the end for the stun's length).
* Test letter `n` in REPOP_TEST_CLASH = this charge is left to the normal AI (`wn`: stun, then the normal AI). `out/fsmx.py` lists the
  transitions of a TU state machine builder (82748170 = enemy).

## Camera, button prompt, slow motion (2026-12-22, `clash.cpp`)
* **Camera = data.** The camera zones of all 15 DLC arenas share rulebook d24204ce "DLC01_Fight" with the rules "Player Sprint", "Enemy Sprint",
  "BD Sprint", "HU Sprint". They wait for the game state {0x96 Fight, 0x137 attacker | 0x138 defender, 0x139 start / 0x13a stop / 0x13b sprint}.
  The same states drive DLC audio rules (DLC_Sprint_Clash_Wind / _Oppression) and effects (SprintAttack_*), so those run now too.
* **Setting a state:** PC 0x6BBF90 (mgr [F37F28], entity+0xc4, a, b, c) looks each id up in a state tree that ends at 0x136 and gives up on unknown
  ids. The part behind it, 0x6BADB0 `GameState_Set` (mgr, entity+0xc4, path object), takes any id. Current state: [mgr+0x108][i]+0x50, array
  pointer at +4; i = 0 Prince, 1 Elika, 2 enemies (0x691540).
* **Prompt = the quick-time prompt:** `Prompt_Show` 0x65A770 (duel mgr+0xc, 1 = tap / 0 = once, button), `Prompt_Hide` 0x4F27A0 (duel mgr+0x20,
  success). Pressed flag: [mgr+0x108][0]+0x14. Only when the Prince charges.
* **Slow motion** (TU 827FD370): only for the Prince, decided once when his sprint begins: r = (distance - 6.25) / 3. r <= 0.3: contact at once
  (so up to 7.15 m); r < 1 (up to 9.25 m): speed r for (1.5 - 1/30) / r + 1/30 s, ended by contact or stop. From farther away there is none.
  `SlowMotion_Start` 0x9035F0 (mgr [F38218], speed, fade in, hold, fade out), `SlowMotion_Stop` 0x8D10E0.
* `pctest.py --burst REGEX` = 24 screenshots at 0.12 s, for things too short for `--shoton`.
* **Tested** (King, arena 1, by script): Steam and GOG: sprint, prompt, slow motion, contact, quick-time event won, states back to normal. Steam
  only: letting go (prompt fails, 0x13a, back to normal), the King's charge (own camera, no prompt), slow motion measured: 250 ms of the game in
  375 ms. Not tested: real key taps with the prompt, the other enemies and arenas, a gamepad.
* `REPOP_TEST_CLASHMAX=9.5` with a Prince offset of -9 in REPOP_TEST_LEDGE gives a sprint with slow motion; without it the first charge
  starts at 10.2 m, before the fighters are placed.

## The remaining parts (2026-12-23, `clash.cpp`)
* **RequestClash (0x48) kinds** (handler 827446DC; row = GoDuelDataAddon + 4 + 0x34 * level): 0 fight start (f2), 1 after a shape-shift (+0x10, not
  ported with it), 2 guard raised and 4 (chance constant 0: never), 3 the Prince's guard runs out after 15 s (+0x18; PC 0x825E50), 5 attack goal (+0x20),
  6 distance step returns true (+0x24; PC 0x7D33A0, may repeat every frame as in the TU). Success = wish + delay timer. Chances 3 / 6 by level 1..4:
  Hunter 0 / 1; BigDefense and King .25 .25 .5 .5 for both; MonsterX .25 .5 .5 .75 for both.
* **WonClash (0x47):** the enemy wins -> goal reset, new chain, starting with its second attack (82744598).
* **Stun:** loop [17] at least once, repeated while `stunTime` (params[1]: 0.5 Hunter, King; 1 BigDefense, MonsterX) minus the end action is not over, then end
  [18]. King 0.96 + 0.46 s. PC state 23 takes the three actions itself (slot 0x12c: a, b, c; it hangs if another action is played into it).
  Game state {0x96, 0x13c}. The 4.4 s noted at first were the King's native weak state right after it.
* **While it runs:** collision layer 0x14 pushed, velocity 0 for both fighters; Elika kept out (PC 0x7CC970).
* **f4:** a part of a complex attack with +0x1c set does not send event 0x34 (weak state) in Ballroom 1 and 2 (PC 0x802DA0). Hook in place, case not seen in a test.
* **Tested:** King (arena 1 GOG, arenas 1 + 2 Steam, there with Elika), Warrior = BigDefense (area 3, GOG): both sides winning, stun, chain; guard and distance
  triggers. Every run ended with a normal quit, exit code 0. Not tested: Hunter, MonsterX (never fought on PC, see below), gamepad.
* Test: letters e and g (guard runs out after 2 s); `REPOP_TEST_SPEED=5`; Warrior: `--docs out/pctest/docs_a3`, `REPOP_TEST_TELEPORT="5:@83fe8004"`.

## Shape-shifting (2026-12-23, `shapeshift.cpp`, `duel.cpp`, `struggle.cpp`)
The enemy of the arenas with EnemySpawnEvent f1 (areas 3, 5, 8, 10) changes between the Warrior (BigDefense, NPC subtype 9) and the Hunter (7). Each arena has a spawner
for both. Before this the Warrior never changed on PC.
* **Triggers.** Warrior -> Hunter: the Prince wins a ledge struggle against him (825F9E40; the struggle ends without its animations and without telling the fighters
  who won, 82635B30). Hunter -> Warrior: goal step 826E5550, before PC 0x806230: 15 / 25 / 20 / 15 / 15 s (difficulty 0..4) after he came, once the enemy is free and
  the Prince at least 8 m away (12 m at level 4); and at once on goal event 27 (RestartAfterPlayerDeath: Elika has saved the Prince), end of case 82742FE4.
* **Interaction** type 0x20, vtable 8205E598, states built in 82803488: start (0x13e): both play their start action. Load (0x140, 827F4388): the enemy leaves the
  interaction, his spawner is reset, his slot cleared (82704C08); 0.1 s later the arena's next spawner is asked for its NPC (82731950). Meanwhile the Prince loops. When the new
  one is ready he gets the old one's health, health cap (goal +0x76c), position and turn (827F45F0) and, as the Hunter, a wish to charge (RequestClash 1: chance .5 .25 .75 .25).
  End (0x142): both play the end action. Elika plays the Prince's actions.
* **What the TU changed around it** and PC needed: interface +0x10 (TU +0x14) = 1, or the end of the old enemy's behaviour ends the duel (0x802230); "fight over" (0x7D5690) is
  false while a new enemy is on his way; the running fight sets up a new enemy (0x82D160, PC: with +0x259 = 0, TU: flag +0x35e); an NPC may report in while the fight runs;
  arena +0x53 = 0, or 0x7F4A70 refuses a second boss; the slot's arena flags +0x25b..+0x25d must survive the clearing (+0x25b: see below);
  spawners take turns (PC picks one at random); 0x7CD080 reads the enemy without asking whether there is one.
* Tested by script: areas 3 (GOG, Steam), 5, 8, 10 (GOG) with a forced first change; back by event 27, the Hunter's charge on arrival, quitting in area 3. The ledge trigger only with a won *wall* struggle (`REPOP_TEST_SHIFTWALL`), not with
  a real ledge.
* **User's hand test (2026-12-23, Steam, controller):** all fights won with the picker; the real ledge trigger worked in areas 3, 5, 8 and 10, Elika's rescue changed him back,
  clashes fine. One fault: in areas 5 and 10 the Hunter came 3.7 s after the smoke (0.1-0.2 s in 3 and 8).
* **Entrance skipped (fixes that).** +0x25b (TU +0x360): 1 = he plays his entrance in state 0, 0 = he does not. The level's DuelArenaEvent (+0x38) sets it: 1 in areas 5 and
  10, 0 in 3 and 8. State 0 accepts no interaction, so the shift waited for the entrance of a hidden Hunter (18e34003, 3.56 s; only its black effects showed). Now 0 during the
  change, the level's value afterwards. **Our own choice:** read statically, the TU has the same wait (82748170, 8271FD18 and 827E3350 match the PC, 82704C08 keeps the flag);
  not seen running. Its rule "ShapeShafter_Stop" ends FX_DLC_ShapeShifter_Loop only at state 0x142, so the smoke was perhaps meant to cover the whole wait.
  After: 0.1-0.2 s in all four areas (GOG), area 10 both ways on GOG and Steam.
  To be investigated later: `notes/differences.md`.
* Not ported: 8261C858 (counts the changes; for an achievement?). 82675368 (value 6 when f1 is set) is not music, as first noted here, but the Xbox presence text (0x8001 = X_CONTEXT_PRESENCE).
* Test: `REPOP_TEST_SHIFT=seconds` changes that often in both directions (negative: only the Warrior; the Hunter keeps to his rules), `REPOP_TEST_SHIFTWALL=1` lets a won wall struggle count.

## Epilogue music (2026-12-23, `tools/audio.py`)
* `DLC_Start_Platforming_*_From_Silence` and `DLC_Start_Generic_Fight_From_Silence` pick one of three music types at random: 0, 1, 7 of `DLC_SoundMusicBank`. 1 and 7 are tracks
  of the base game; 0 (event 4779aa, sound 4779a9) is new: 180 s, five layers (quiet to loud), 28 MB. A fight switches the track that is playing to its fight layer
  (SoloTrackAudioExecution, variable "AFS"). The boss fight (type 5) is base game music.
* The new track was silent on PC until now: the converter had skipped "multi-layer" sounds. Format: docstring of `tools/audio.py`; the base game has such tracks on both platforms.
* Checked on GOG with a recording of the game's sound, matched against the 360 layers: layer 5 during the fight, no gaps in 24 s. Not converted: 0045eeb6 (memory variant; its user is 0045eeb7 in the Hammam, see `remaining_gaps.md`).
* `tools/objindex.py` had left an empty `base.jsonl.gz` behind (a run of 2026-12-21 that stopped); a conversion with it silently remaps no ids. Now it is written aside first and
  `convert.py` stops when ids are missing. The PC index must not contain the mod's own files in the Steam folder.

## Hand tests of the fights
`tools/test_fights.bat`: starts the installed game with a save of its own right before a chosen fight (areas 3, 5, 8, 10, 11), real saves untouched.
