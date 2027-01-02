// Included inside the EOS provider. Discovery uses a separate handle so that
// refreshing the list cannot replace authentication or join searches.
std::string listing_title( EOS_HLobbyDetails details, EOS_ProductUserId owner )
{
    const auto title = attribute( details, title_key, nullptr );
    if( !title.empty() && title.size() <= 128 &&
        std::none_of( title.begin(), title.end(), []( unsigned char c ) {
        return c < 32 || c == 127;
    } ) ) {
        return title;
    }
    const auto nickname = owner ? normalize_name( attribute( details, name_key, owner ) ) : "";
    return default_title( nickname.empty() ? "玩家" : nickname );
}

void finish_scan( bool success )
{
    if( state.scan ) {
        state.api.EOS_LobbySearch_Release( std::exchange( state.scan, nullptr ) );
    }
    state.list.busy = false;
    state.list.failed = !success;
    state.list.scanned = true;
    state.next_scan = clock_type::now() + ( success ? 5s : 8s );
}

bool search_bucket( EOS_HLobbySearch &scan, const char *bucket, EOS_LobbySearch_OnFindCallback callback )
{
    EOS_Lobby_CreateLobbySearchOptions create{};
    create.ApiVersion = EOS_LOBBY_CREATELOBBYSEARCH_API_LATEST;
    create.MaxResults = EOS_LOBBY_MAX_SEARCH_RESULTS;
    if( state.api.EOS_Lobby_CreateLobbySearch( state.lobby, &create, &scan ) !=
        EOS_EResult::EOS_Success ) {
        return false;
    }
    EOS_Lobby_AttributeData field{};
    field.ApiVersion = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
    field.Key = EOS_LOBBY_SEARCH_BUCKET_ID;
    field.ValueType = EOS_EAttributeType::EOS_AT_STRING;
    field.Value.AsUtf8 = bucket;
    EOS_LobbySearch_SetParameterOptions filter{};
    filter.ApiVersion = EOS_LOBBYSEARCH_SETPARAMETER_API_LATEST;
    filter.Parameter = &field;
    filter.ComparisonOp = EOS_EComparisonOp::EOS_CO_EQUAL;
    if( state.api.EOS_LobbySearch_SetParameter( scan, &filter ) != EOS_EResult::EOS_Success ) {
        return false;
    }
    EOS_LobbySearch_FindOptions find{};
    find.ApiVersion = EOS_LOBBYSEARCH_FIND_API_LATEST;
    find.LocalUserId = state.local;
    state.api.EOS_LobbySearch_Find( scan, &find, nullptr, callback );
    return true;
}

template<typename Visitor>
void visit_results( EOS_HLobbySearch scan, Visitor visit )
{
    EOS_LobbySearch_GetSearchResultCountOptions count{};
    count.ApiVersion = EOS_LOBBYSEARCH_GETSEARCHRESULTCOUNT_API_LATEST;
    const auto size = state.api.EOS_LobbySearch_GetSearchResultCount( scan, &count );
    for( uint32_t index = 0; index < size; ++index ) {
        EOS_LobbySearch_CopySearchResultByIndexOptions copy{};
        copy.ApiVersion = EOS_LOBBYSEARCH_COPYSEARCHRESULTBYINDEX_API_LATEST;
        copy.LobbyIndex = index;
        EOS_HLobbyDetails details = nullptr;
        if( state.api.EOS_LobbySearch_CopySearchResultByIndex( scan, &copy, &details ) !=
            EOS_EResult::EOS_Success || !details ) {
            continue;
        }
        EOS_LobbyDetails_CopyInfoOptions opt{};
        opt.ApiVersion = EOS_LOBBYDETAILS_COPYINFO_API_LATEST;
        EOS_LobbyDetails_Info *info = nullptr;
        if( state.api.EOS_LobbyDetails_CopyInfo( details, &opt, &info ) == EOS_EResult::EOS_Success &&
            info ) {
            visit( details, info );
            state.api.EOS_LobbyDetails_Info_Release( info );
        }
        state.api.EOS_LobbyDetails_Release( details );
    }
}

void EOS_CALL scanned( const EOS_LobbySearch_FindCallbackInfo *event )
{
    if( !state.scan ) {
        return;
    }
    std::vector<room_entry> rooms;
    if( event->ResultCode == EOS_EResult::EOS_Success ) {
        visit_results( state.scan, [&]( EOS_HLobbyDetails details, const EOS_LobbyDetails_Info *info ) {
            const auto code = normalize_code( attribute( details, code_key, nullptr ) );
            const auto access = attribute( details, access_key, nullptr );
            if( !code.empty() && info->BucketId && std::strcmp( info->BucketId, game_bucket ) == 0 &&
                info->MaxMembers > 0 && info->AvailableSlots <= info->MaxMembers &&
                ( access.empty() || access == "open" || access == "locked" ) ) {
                rooms.push_back( { code, listing_title( details, info->LobbyOwnerUserId ),
                                   info->MaxMembers - info->AvailableSlots, info->MaxMembers, access == "locked" } );
            }
        } );
    } else if( event->ResultCode != EOS_EResult::EOS_NotFound ) {
        finish_scan( false );
        return;
    }
    std::sort( rooms.begin(), rooms.end(), []( const room_entry &a, const room_entry &b ) {
        return a.title == b.title ? a.code < b.code : a.title < b.title;
    } );
    state.list.rooms = std::move( rooms );
    finish_scan( true );
}

void scan_rooms()
{
    state.list.busy = true;
    if( !search_bucket( state.scan, game_bucket, scanned ) ) {
        finish_scan( false );
    }
}

// A private room still needs searchable metadata. EOS membership alone does
// not authorize a player. Only open the gameplay channel after host approval.
bool access_packet( EOS_ProductUserId id, const game_peer &peer, const std::string &body )
{
    const auto packet = peer.outgoing + body;
    EOS_P2P_SendPacketOptions options{};
    options.ApiVersion = EOS_P2P_SENDPACKET_API_LATEST;
    options.LocalUserId = state.local;
    options.RemoteUserId = id;
    options.SocketId = &game_socket;
    options.Channel = game_channel;
    options.bAllowDelayedDelivery = EOS_TRUE;
    options.bDisableAutoAcceptConnection = EOS_TRUE;
    options.Reliability = EOS_EPacketReliability::EOS_PR_ReliableOrdered;
    options.Data = packet.data();
    options.DataLengthBytes = static_cast<uint32_t>( packet.size() );
    return state.api.EOS_P2P_SendPacket( state.p2p, &options ) == EOS_EResult::EOS_Success;
}

void reject_join( access_error error )
{
    state.checking = false;
    state.access_issue = error;
    current.pending = false;
    state.key.clear();
    leave();
}

void check_access( EOS_ProductUserId sender, game_peer &peer, std::string_view payload )
{
    if( current.host ) {
        if( payload.size() != 36 || payload.substr( 0, 4 ) != "PWD1" || peer.rejected ) {
            return;
        }
        const bool valid = state.key.accepts( state.id, peer.self_key, peer.key, payload.substr( 4 ) );
        if( access_packet( sender, peer, valid ? "YES1" : "BAD1" ) ) {
            peer.authorized = valid;
            peer.rejected = !valid;
            if( !valid ) {
                state.access_deadlines[sender] = clock_type::now() + 3s;
            }
            state.next_refresh = {};
        }
    } else if( state.checking && sender == state.owner ) {
        if( payload == "BAD1" ) {
            reject_join( access_error::denied );
        } else if( payload == "YES1" ) {
            peer.authorized = true;
            state.checking = false;
            current.pending = false;
            current.code = state.requested_code;
            state.last_guest_id = state.id;
            state.last_guest_code = current.code;
        }
    }
}
