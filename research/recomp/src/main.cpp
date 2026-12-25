// The Xbox 360 game, recompiled with ReXGlue (research only, see notes/recomp.md)

#include <rex/app/title_app.h>

#include "generated/default/recomp_init.h"

class RecompApp : public rex::app::TitleApp {
 public:
  RecompApp() : TitleApp("recomp", kPPCImageConfig) {}
};

REX_TITLE_APP(RecompApp)
