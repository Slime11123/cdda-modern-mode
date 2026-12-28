#pragma once
#ifndef CATA_SRC_REALTIME_SPELL_PICKER_H
#define CATA_SRC_REALTIME_SPELL_PICKER_H

#include <functional>
#include <string>
#include <vector>

class Character;

namespace realtime
{
struct spell_group;
// A local presenter returns one-based rows, or no rows to cancel.
// The activity retains responsibility for validation and payment.
using spell_picker = std::function<std::vector<int>( Character &, const spell_group &,
                     const std::string & )>;
void finish_local_spell_cast( Character &who, const spell_picker &pick );
} // namespace realtime

#endif // CATA_SRC_REALTIME_SPELL_PICKER_H
