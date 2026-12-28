// Depth of field off (unsealed.ini [Display] DepthOfField = 0; 1 or missing = as in the game). Our own addition.
//
// The post effects of a frame come from one settings object. Its DepthOfFieldSettings (6579df3e) is at +0x4f8: +4 on, +8 distance that is sharp, +0xc
// range until the full blur, +0x10 and +0x14 strength of the blur nearer and farther (g_depthoffieldparams of ekdepthoffield.fx). The function that
// draws the effects tests the switch at 0xAFB518. Before that 0xAEDBC0 counts the effects that are on, since the last one has to draw into the final
// picture: it must leave this one out as well. Both tests get an unconditional jump; the settings themselves are not changed.
#include "extras/depthoffield.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstdint>
#include <cstring>

void InstallDepthOfField() {
  if (ConfigOn("Display", "DepthOfField", true)) return;
  // cmp byte [settings+0x4fc], 0; je
  static const uint8_t kDraw[] = {0x80, 0xBB, 0xFC, 0x04, 0x00, 0x00, 0x00, 0x74};
  static const uint8_t kCount[] = {0x80, 0xBF, 0xFC, 0x04, 0x00, 0x00, 0x00, 0x74};
  uintptr_t draw = Sym("PostEffects_DepthOfFieldTest"), count = Sym("PostEffects_Count");
  if (!draw || !count || memcmp((void*)draw, kDraw, sizeof kDraw) || memcmp((void*)(count + 0x9B), kCount, sizeof kCount)) {
    Log("depth of field: NOT switched off");
    return;
  }
  const uint8_t jmp = 0xEB;
  WriteMem(draw + 7, &jmp, 1);
  WriteMem(count + 0x9B + 7, &jmp, 1);
  Log("depth of field: off");
}
