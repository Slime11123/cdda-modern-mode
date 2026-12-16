#pragma once
#ifndef CATA_SRC_NPC_ORDERS_H
#define CATA_SRC_NPC_ORDERS_H
#include <string>
#include <vector>
#include "npc_opinion.h"

class avatar;
class npc;
namespace npc_orders
{
enum class kind { follow, guard };
// Resolve a saved character ID on demand. An absent leader must not redirect a follower.
avatar *leader( const npc &person );
// Native dialogue can pump multiplayer input while a modal menu is open.
class conversation
{
    public:
        conversation( const npc *speaker, const avatar &player );
        ~conversation();
        conversation( const conversation & ) = delete;
        conversation &operator=( const conversation & ) = delete;
        bool accepted() const {
            return allowed;
        }
    private:
        const npc *held = nullptr;
        bool allowed = true;
};
bool speaking( const npc &person );
std::string warehouse_receipt( int speaker );
void finish_warehouse_directions( avatar &customer, int speaker );
// Only the host uses op_of_u. Looking at a stranger must not persist first contact.
npc_opinion first_impression( const npc &person, const avatar &you );
npc_opinion opinion_for( const npc &person, const avatar &you );
void remember_opinion( npc &person, const avatar &you, const npc_opinion &opinion );
std::string opinion_text( const npc_opinion &opinion );
// Native shouted follower commands; queries do not change actor state.
bool can_issue( const avatar &you, const npc &person, kind order );
bool issue( avatar &you, npc &person, kind order );
int issue_squad( avatar &you, const std::vector<npc *> &companions, kind order );
}
#endif
