// Short generated click sounds (16-bit mono PCM WAV), so no sound files are needed.
#pragma once

#include <string>

#include "core/Settings.h"

namespace mm {

// `variant` shifts the pitch so different pointers sound different. Returns an
// empty string for ClickSound::Off / File.
std::string makeClickWav(ClickSound kind, int volumePercent, int variant);

}  // namespace mm
