// repop - ReXGlue Recompiled Project

#include <rex/app/title_app.h>

#include "generated/default/repop_init.h"

class RepopApp : public rex::app::TitleApp {
 public:
  RepopApp() : TitleApp("repop", kPPCImageConfig) {}
};

REX_TITLE_APP(RepopApp)
