#pragma once
// Tests only (UNSEALED_TEST_ROUTE), see routelog.cpp.
void InstallRouteLog();
void ReplayLoading();     // the game loads a part of the map
void InstallRoutePlay();  // UNSEALED_TEST_REPLAY, routeplay.cpp
bool RouteOn();
struct HandsPlace {       // routehands.cpp: where he pulls a ring or turns a crank
  float x, y, z, facing;  // radians
  float cx, cy, turn;     // the middle of the crank, degrees counterclockwise
};
bool HandsTick(unsigned char* prince, const HandsPlace& place, int kind);  // each frame until it says that it is over
bool HandsBusy();                                                          // he has begun with it
void HandsLaunched();                                                      // an energize plate launches him
void HandsOver();                                                          // he goes on somewhere else
void HandsPause();                                                         // the game moves him or shows something
void ReplayScene(unsigned id, int state);                                  // routeplay.cpp; a scene has changed its state
int PrinceMoveMode(unsigned char* prince);                                 // Actor_MoveMode, -1 = unknown
void RouteEvent(const char* kind, const char* fmt, ...);
