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
