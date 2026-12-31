// Cheats (unsealed.ini [Trainer], all off by default). Our own addition, in the main game and in the Epilogue.
#include "trainer/trainer.h"
#include "core/config.h"

void InstallTrainer() {
  if (ConfigOn("Trainer", "NoDamage")) InstallNoDamage();
  if (ConfigOn("Trainer", "ElikaNeverDown")) InstallElikaUp();
  if (ConfigOn("Trainer", "OneHitKill")) InstallOneHitKill();
}
