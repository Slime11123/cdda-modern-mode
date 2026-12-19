#pragma once
#ifndef CATA_SRC_FP3D_TARGETED_BIONIC_H
#define CATA_SRC_FP3D_TARGETED_BIONIC_H

#include "coords_fwd.h"

class avatar;
class map;
struct bionic;

namespace realtime
{
// Stock, non-scripted abilities which can take an explicit nearby map target.
bool targeted_implant( const bionic &bio );
bool implant_targetable( const avatar &who, map &here, const bionic &bio,
                         const tripoint_abs_ms &target );
bool activate_targeted_implant( avatar &who, map &here, bionic &bio,
                                const tripoint_abs_ms &target );
}
#endif
