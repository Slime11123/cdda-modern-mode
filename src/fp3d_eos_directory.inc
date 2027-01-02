// Included by fp3d_eos_lobby.cpp after the SDK table and attribute reader.
// Use a second, migratable lobby. It never supplies game peers, room codes,
// player IDs for saves, or permissions.
constexpr char status_key[] = "cdda_status_v1";
static_assert( EOS_LOBBY_MAX_LOBBY_MEMBERS == directory_pages::page_size );

void finish_directory_scan()
{
    if( state.directory_scan ) {
        state.api.EOS_LobbySearch_Release( std::exchange( state.directory_scan, nullptr ) );
    }
    state.scanning_from.clear();
}

void EOS_CALL directory_scanned( const EOS_LobbySearch_FindCallbackInfo *event )
{
    auto &d = state.hall;
    if( !state.directory_scan || directory_name.empty() || d.id.empty() ||
        state.scanning_from != d.id ) {
        finish_directory_scan();
        return;
    }
    directory_pages::cache::pages found;
    if( event->ResultCode == EOS_EResult::EOS_Success ) {
        visit_results( state.directory_scan, [&]( EOS_HLobbyDetails details, const auto *info ) {
            if( !info->LobbyId || !info->BucketId || std::strcmp( info->BucketId, directory_pages::bucket ) != 0 ||
                d.id == info->LobbyId || !directory_pages::valid_page( info->LobbyId ) ||
                info->MaxMembers > directory_pages::page_size || info->AvailableSlots >= info->MaxMembers ) {
                return;
            }
            directory_pages::snapshot chunks;
            for( size_t i = 0; i < chunks.size(); ++i ) {
                chunks[i] = attribute( details, directory_pages::key( i ).c_str(), nullptr );
            }
            found.emplace( info->LobbyId, directory_pages::unpack( chunks,
                           info->MaxMembers - info->AvailableSlots ) );
        } );
    }
    const auto now = clock_type::now();
    if( event->ResultCode == EOS_EResult::EOS_Success || event->ResultCode == EOS_EResult::EOS_NotFound ) {
        d.pages.replace( std::move( found ), now );
        d.pages.merge( roster, d.id, now );
    }
    finish_directory_scan();
}

void directory_retry( EOS_EResult result )
{
    auto &d = state.hall;
    d.busy = false;
    d.next = clock_type::now() + 10s;
    roster.retrying = true;
    if( result == EOS_EResult::EOS_Lobby_LobbyAlreadyExists ) {
        // Another player won the race to create this directory.
        d.next = clock_type::now() + 1s;
    } else if( result == EOS_EResult::EOS_Lobby_TooManyPlayers && d.id.empty() ) {
        ++d.page;
        d.next = clock_type::now() + 1s;
    }
}

void directory_entered( EOS_EResult result, const char *id )
{
    auto &d = state.hall;
    if( result != EOS_EResult::EOS_Success || !id || d.target != id ) {
        directory_retry( result );
        return;
    }
    d.id = id;
    state.scanning_from.clear();
    d.busy = false;
    d.next = {};
    d.sent.clear();
    roster = {};
}

void EOS_CALL directory_created( const EOS_Lobby_CreateLobbyCallbackInfo *data )
{
    directory_entered( data->ResultCode, data->LobbyId );
}

void EOS_CALL directory_joined( const EOS_Lobby_JoinLobbyByIdCallbackInfo *data )
{
    if( data->ResultCode != EOS_EResult::EOS_NotFound || directory_name.empty() ) {
        directory_entered( data->ResultCode, data->LobbyId );
        return;
    }
    EOS_Lobby_CreateLobbyOptions create{};
    create.ApiVersion = EOS_LOBBY_CREATELOBBY_API_LATEST;
    create.LocalUserId = state.local;
    create.MaxLobbyMembers = EOS_LOBBY_MAX_LOBBY_MEMBERS;
    create.PermissionLevel = EOS_ELobbyPermissionLevel::EOS_LPL_PUBLICADVERTISED;
    create.BucketId = directory_pages::bucket;
    create.LobbyId = state.hall.target.c_str();
    create.bEnableJoinById = EOS_TRUE;
    create.bDisableHostMigration = EOS_FALSE;
    state.api.EOS_Lobby_CreateLobby( state.lobby, &create, nullptr, directory_created );
}

void EOS_CALL directory_updated( const EOS_Lobby_UpdateLobbyCallbackInfo *data )
{
    auto &d = state.hall;
    if( d.id.empty() || ( data->LobbyId && *data->LobbyId && d.id != data->LobbyId ) ) {
        return;
    }
    if( data->ResultCode != EOS_EResult::EOS_Success && data->ResultCode != EOS_EResult::EOS_NoChange ) {
        directory_retry( data->ResultCode );
        return;
    }
    d.busy = false;
    d.sent = d.sending;
    d.sent_page = std::move( d.sending_page );
    d.next = {};
    roster.retrying = false;
}

void publish_directory( const std::string &value, directory_pages::snapshot page )
{
    auto &d = state.hall;
    EOS_Lobby_UpdateLobbyModificationOptions options{};
    options.ApiVersion = EOS_LOBBY_UPDATELOBBYMODIFICATION_API_LATEST;
    options.LocalUserId = state.local;
    options.LobbyId = d.id.c_str();
    EOS_HLobbyModification change = nullptr;
    auto result = state.api.EOS_Lobby_UpdateLobbyModification( state.lobby, &options, &change );
    if( result == EOS_EResult::EOS_Success ) {
        d.sending = value;
        d.sending_page = std::move( page );
        EOS_Lobby_AttributeData data{};
        data.ApiVersion = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
        data.Key = status_key;
        data.ValueType = EOS_EAttributeType::EOS_AT_STRING;
        data.Value.AsUtf8 = d.sending.c_str();
        EOS_LobbyModification_AddMemberAttributeOptions add{};
        add.ApiVersion = EOS_LOBBYMODIFICATION_ADDMEMBERATTRIBUTE_API_LATEST;
        add.Attribute = &data;
        // EOS private attributes are only readable by the publishing user.
        add.Visibility = EOS_ELobbyAttributeVisibility::EOS_LAT_PUBLIC;
        if( d.sent != value ) {
            result = state.api.EOS_LobbyModification_AddMemberAttribute( change, &add );
        }
        if( d.owner ) {
            EOS_LobbyModification_AddAttributeOptions publish{};
            publish.ApiVersion = EOS_LOBBYMODIFICATION_ADDATTRIBUTE_API_LATEST;
            publish.Visibility = EOS_ELobbyAttributeVisibility::EOS_LAT_PUBLIC;
            publish.Attribute = &data;
            for( size_t i = 0; i < d.sending_page.size() && result == EOS_EResult::EOS_Success; ++i ) {
                if( d.sent_page[i] == d.sending_page[i] ) {
                    continue;
                }
                const auto key = directory_pages::key( i );
                data.Key = key.c_str();
                data.Value.AsUtf8 = d.sending_page[i].c_str();
                result = state.api.EOS_LobbyModification_AddAttribute( change, &publish );
            }
        }
        if( result == EOS_EResult::EOS_Success ) {
            EOS_Lobby_UpdateLobbyOptions update{};
            update.ApiVersion = EOS_LOBBY_UPDATELOBBY_API_LATEST;
            update.LobbyModificationHandle = change;
            d.busy = true;
            state.api.EOS_Lobby_UpdateLobby( state.lobby, &update, nullptr, directory_updated );
        }
        state.api.EOS_LobbyModification_Release( change );
    }
    if( result != EOS_EResult::EOS_Success ) {
        directory_retry( result );
    }
}

bool read_directory()
{
    auto &d = state.hall;
    EOS_Lobby_CopyLobbyDetailsHandleOptions copy{};
    copy.ApiVersion = EOS_LOBBY_COPYLOBBYDETAILSHANDLE_API_LATEST;
    copy.LocalUserId = state.local;
    copy.LobbyId = d.id.c_str();
    EOS_HLobbyDetails details = nullptr;
    if( state.api.EOS_Lobby_CopyLobbyDetailsHandle( state.lobby, &copy, &details ) != EOS_EResult::EOS_Success ) {
        return false;
    }
    EOS_LobbyDetails_GetMemberCountOptions count{};
    count.ApiVersion = EOS_LOBBYDETAILS_GETMEMBERCOUNT_API_LATEST;
    const auto members = state.api.EOS_LobbyDetails_GetMemberCount( details, &count );
    std::vector<player_status> players;
    bool present = false;
    for( uint32_t i = 0; i < members; ++i ) {
        EOS_LobbyDetails_GetMemberByIndexOptions at{};
        at.ApiVersion = EOS_LOBBYDETAILS_GETMEMBERBYINDEX_API_LATEST;
        at.MemberIndex = i;
        const auto user = state.api.EOS_LobbyDetails_GetMemberByIndex( details, &at );
        if( !user ) {
            continue;
        }
        present |= user == state.local;
        if( auto player = decode_status( attribute( details, status_key, user ), user == state.local ) ) {
            players.push_back( *player );
        } else if( user != state.local ) {
            // Membership can arrive before its attributes, or from an older build.
            players.push_back( { fp3d_ui::text( "Player", "玩家" ), activity::syncing, false } );
        }
    }
    EOS_LobbyDetails_GetLobbyOwnerOptions owner{};
    owner.ApiVersion = EOS_LOBBYDETAILS_GETLOBBYOWNER_API_LATEST;
    d.owner = state.api.EOS_LobbyDetails_GetLobbyOwner( details, &owner ) == state.local;
    if( !d.owner ) {
        d.sent_page = {};
    }
    state.api.EOS_LobbyDetails_Release( details );
    if( present ) {
        d.pages.update_local( roster, d.id, std::move( players ), clock_type::now() );
    }
    return present;
}

void EOS_CALL directory_left( const EOS_Lobby_LeaveLobbyCallbackInfo * )
{
    state.hall = {};
    roster = {};
}

void tick_directory( clock_type::time_point now )
{
    auto &d = state.hall;
    if( d.busy || !state.local ||
        ( current.status != connection::authenticated && current.status != connection::connected ) ) {
        return;
    }
    if( directory_name.empty() ) {
        if( !d.id.empty() ) {
            EOS_Lobby_LeaveLobbyOptions leave_options{};
            leave_options.ApiVersion = EOS_LOBBY_LEAVELOBBY_API_LATEST;
            leave_options.LocalUserId = state.local;
            leave_options.LobbyId = d.id.c_str();
            d.busy = true;
            state.api.EOS_Lobby_LeaveLobby( state.lobby, &leave_options, nullptr, directory_left );
        }
        return;
    }
    if( now < d.next ) {
        return;
    }
    d.next = now + 1s;
    if( d.id.empty() ) {
        d.target = directory_pages::prefix + std::to_string( d.page );
        EOS_Lobby_JoinLobbyByIdOptions options{};
        options.ApiVersion = EOS_LOBBY_JOINLOBBYBYID_API_LATEST;
        options.LocalUserId = state.local;
        options.LobbyId = d.target.c_str();
        d.busy = true;
        state.api.EOS_Lobby_JoinLobbyById( state.lobby, &options, nullptr, directory_joined );
        return;
    }
    // Only local membership can be republished. Never feed a merged roster back to EOS.
    if( !read_directory() ) {
        if( ++d.misses >= 3 ) {
            d = {};
            roster = {};
            directory_retry( EOS_EResult::EOS_NotFound );
        }
        return;
    }
    d.misses = 0;
    // Only the title displays remote pages. Keep publishing in every game mode.
    if( playing == activity::online && !state.directory_scan && now >= d.scan_after ) {
        d.scan_after = now + 10s;
        state.scanning_from = d.id;
        if( !search_bucket( state.directory_scan, directory_pages::bucket, directory_scanned ) ) {
            finish_directory_scan();
        }
    }
    const auto value = encode_status( directory_name, playing );
    auto page = d.owner ? directory_pages::pack( d.pages.local, value ) : directory_pages::snapshot{};
    if( d.sent != value || ( now >= d.publish_after && d.sent_page != page ) ) {
        d.publish_after = now + 2s;
        publish_directory( value, std::move( page ) );
    }
}
