// band3 - ReXGlue Recompiled Project

#include "generated/band3_init.h"

#include "band3_app.h"

// Init, then frames while band3's launcher is up (its Play takes it down, or
// its Quit asks to shut down), then the title
static int Band3Main(Band3App& app, const rex::CLIArgList& args) {
  if (app.Init(args)) {
    while (app.LauncherOpen() && app.RunFrame()) {
    }
    if (!rex::app::IsShutdownRequested() && app.LaunchTitle()) {
      app.Run();
    }
  }
  return app.Shutdown();
}

REX_TITLE_APP_MAIN(Band3App, Band3Main)
