// GDI+ include that works with NOMINMAX.
#pragma once

#include "platform/Win.h"

#include <algorithm>

namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus

#include <objidl.h>
#include <gdiplus.h>
