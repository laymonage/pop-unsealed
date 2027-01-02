#pragma once
void InstallFrameSteps();  // movements that count frames instead of time
float FrameStep();         // the part of 1/30 s that this frame takes, 1 at 30 fps and below
unsigned FrameCount();

// pendulum.cpp
bool InstallPendulum();
bool PendulumHolds();  // on this thread the update shows a pose, and nothing may move
void PendulumForget();

// cloth.cpp
bool InstallCloth();
void ClothForget();

// physics.cpp
bool InstallPhysics(bool fix);  // false: only counted
float PhysicsSeconds();         // how far physics has gone since the last call
