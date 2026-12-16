#pragma once
#ifndef CATA_SRC_FP3D_PEER_DIALOGUE_H
#define CATA_SRC_FP3D_PEER_DIALOGUE_H

#include <string>
struct dialogue;
struct talk_topic;
const talk_topic &special_talk( const std::string &action );

namespace fp3d_multiplayer
{
bool peer_topic_supported( const std::string &id );
void pop_peer_topic( dialogue &d );
}
#endif
