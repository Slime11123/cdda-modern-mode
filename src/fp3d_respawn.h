#pragma once

class avatar;
class map;

namespace fp3d_multiplayer
{
// The marker lives in the native character save, including while disconnected.
bool awaiting_respawn( const avatar &who );
bool settle_death( avatar &who, map &area, bool keep_inventory );
bool recover_for_respawn( avatar &who );
}
