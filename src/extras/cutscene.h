#pragma once
void InstallCutsceneSkip();  // unsealed.ini [Cutscenes] HoldToSkip, SkipKey

// For UNSEALED_TEST_TELEPORT
unsigned long long CutsceneLastPlayed();      // tick count of the last frame in which a cutscene ran, 0 = none yet
void CutsceneTestStart(unsigned int entity);  // starts the scene of this entity
