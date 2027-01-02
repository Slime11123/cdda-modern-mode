#pragma once

#include <set>

#include "ret_val.h"
#include "type_id.h"

class avatar;
class profession;

// Lives for one character draft, including trips between the trait and background tabs.
class chargen_backgrounds
{
    public:
        ret_val<void> toggle( avatar &who, const profession &background );

    private:
        std::set<trait_id> preexisting;
};
