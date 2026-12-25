// P5 survey: time-coherent captures for the classifier (signals.c). The LO
// sits on each Wi-Fi channel centre in turn; each capture at 40 MS/s keeps
// +-11 MHz (the receiver's flat passband, with a floor learned per LO and
// cell absorbing the droop at the edges), so a whole 20 MHz channel fits in
// one frame. Run at a fixed gain (Panorama's), between sweeps.
#pragma once

#include <stdbool.h>

// One pass over the 2.4 GHz band, or 5 GHz (chips that tune it). Takes the
// capture lock per LO. Returns false if no capture worked.
bool survey_pass(bool five);

// Round robin: the next nlo LOs of the band (Panorama runs a few per sweep so
// its own rate holds). Closes the pass when it wraps.
bool survey_step(bool five, int nlo);
