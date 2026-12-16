#pragma once

#include <array>
#include "fp3d_inventory.h"

namespace fp3d_inventory
{
struct slot_identity {
    itype_id type;
    std::string variant;
    char invlet = 0;
    bool valid = false;
};

struct hotbar {
    std::array<item_location, 8> items;
    std::array<slot_identity, 8> identities;
    int active = 0;
};

// Single simulation thread. Restore the local bar even on rejected requests.
class scoped_hotbar
{
    public:
        explicit scoped_hotbar( hotbar &bar );
        ~scoped_hotbar();
        scoped_hotbar( const scoped_hotbar & ) = delete;
        scoped_hotbar &operator=( const scoped_hotbar & ) = delete;
    private:
        hotbar &state;
        void exchange();
};
}
