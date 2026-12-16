#pragma once
#ifndef CATA_SRC_FP3D_PEER_TRADE_H
#define CATA_SRC_FP3D_PEER_TRADE_H
#if defined(TILES) && defined(ENABLE_FP3D)

#include "fp3d_trade.h"
#include "safe_reference.h"
class avatar;

namespace fp3d_multiplayer
{
// A trade exists only while its peer owns the NPC conversation.
struct peer_trade {
    fp3d_trade::offer view;
    trade_ui::trade_result_t result;
    bool open( avatar &you, npc &trader );
    enum class outcome { editing, cancelled, settled };
    outcome handle( avatar &you, npc &trader, const fp3d_trade::choice &request );
    private:
        bool recalculate( avatar &you, npc &trader );
        bool matches( avatar &you, npc &trader );
        struct source {
            safe_reference<item> object;
            tripoint_abs_ms tile;
            item_location::type kind;
            std::uint64_t id;
        };
        std::vector<source> sources;
        int initial_credit = 0;
        int initial_bank = 0;
};
}
#endif
#endif
