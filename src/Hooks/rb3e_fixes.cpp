#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>
#include <rex/types.h>
#include <cstdint>

// Game bugs RB3Enhanced fixes (source/rb3enhanced.c and its hooks), fixed the
// same way here. Addresses are RB3E's Xbox 360 TU5 ones
// (include/ports_xbox360.h), which match this project's function map.

// HitTracker::RGFret(HitTracker*, int string, int fret): a debug count of the
// pro guitar notes hit, by string and fret, that nothing reads. Its table has
// 20 frets a string, so a 22-fret guitar's notes count into the next string's
// and, on the high E string, past the table's end into whatever follows it.
// RB3E takes this for the cause of the old 22-fret crashes and skips the count,
// as this does.
extern "C" REX_FUNC(HitTracker__RGFret) {}
