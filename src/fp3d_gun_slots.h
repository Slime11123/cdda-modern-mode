#pragma once
#include <string>
#include <utility>
#include <vector>
#include "item.h"
#include "itype.h"

inline std::vector<std::pair<std::string, std::string>> fp3d_gun_slots( const item &gun )
{
    std::vector<std::pair<std::string, std::string>> slots;
    if( gun.is_gun() && !gun.is_gunmod() ) {
        for( const item *mod : gun.gunmods() ) {
            slots.emplace_back( mod->type->gunmod->location.str(), mod->typeId().str() );
        }
        for( const auto &[mount, capacity] : gun.get_mod_locations() ) {
            for( int i = gun.get_free_mod_locations( mount ); i > 0; --i ) {
                slots.emplace_back( mount.str(), "" );
            }
        }
    }
    return slots;
}
