#pragma once
#include <cstdint>
void InstallShapeShiftHooks();
void ShapeShiftTick();                           // game thread, every frame
constexpr int kShapeShift = 0x20;                // interaction type
uint8_t* ShapeShiftSetup(uint8_t* interaction);  // turns a new interaction object of type 4 into a shape-shift
// The Prince has won a ledge struggle against the Warrior: true = he becomes the Hunter instead of falling.
bool ShapeShiftAfterLedge();
void ShapeShiftRequest(bool afterLedge);
void ShapeShiftOnEvent(uint8_t* goal, int type);  // duel event of an enemy
void ShapeShiftForgetFight();                     // the fight is over: the next one may have another enemy at the same address
bool ShapeShiftSpawning();                        // the old enemy is gone, the new one not there yet
bool ShapeShiftHappened(const void* entity);      // this enemy came from a shape-shift
