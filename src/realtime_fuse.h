#pragma once
#include "calendar.h"

class item;

namespace realtime_fuse
{
// Always pass the original duration, never the already scaled deadline.
void start( item &object, time_duration duration, bool explosive = false );
void restore( item &object );
}
