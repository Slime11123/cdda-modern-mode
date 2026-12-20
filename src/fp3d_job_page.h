#pragma once

#include <cstdint>
#include "json.h"

namespace fp3d_multiplayer
{
// Count eligible rows before allocating their execution slots. Only this
// page's rows are bound to the new offer, never offsets from an older menu.
class job_page
{
    public:
        static constexpr int limit = 96;
        explicit job_page( const JsonObject &request ) : page( request.get_int( "page", 0 ) ) {}

        bool take() {
            const auto current = seen++ / limit;
            return current == page;
        }

        bool full() const {
            return seen > ( static_cast<std::int64_t>( page ) + 1 ) * limit;
        }

        void write( JsonOut &out, std::uint64_t entity = 0 ) const {
            if( page || full() ) {
                out.member( "page", page );
                out.member( "more", full() );
                if( entity ) {
                    out.member( "entity", entity );
                }
            }
        }

    private:
        int page;
        std::int64_t seen = 0;
};
} // namespace fp3d_multiplayer
