#pragma once

// A stand-in for band3's layer over the SDK, for the sources in src/ that tests build
// without it (auto_sync_test.cpp): a setting is a plain variable, which the
// test defines.
#define REXCVAR_DECLARE(type, name) extern type FLAGS_##name
#define REXCVAR_GET(name) (FLAGS_##name)
