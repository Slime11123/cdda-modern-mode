#pragma once
#ifndef CATA_SRC_WATER_TABLET_DOSE_H
#define CATA_SRC_WATER_TABLET_DOSE_H

#include "item.h"

namespace water_tablet_dose
{
// Existing saves and inventory previews without item variables use the
// standard tablet. Execution always checks the actual tablet on the owner.
inline int capacity( const item *tablet )
{
    return tablet ? static_cast<int>( tablet->get_var( "water_per_tablet", 4.0 ) ) : 4;
}

constexpr int required( int amount, int per_tablet )
{
    return amount > 0 && per_tablet > 0 ? 1 + ( amount - 1 ) / per_tablet : 0;
}
} // namespace water_tablet_dose

#endif // CATA_SRC_WATER_TABLET_DOSE_H
