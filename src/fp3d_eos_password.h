#pragma once
#include <array>
#include <string>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

namespace fp3d_eos
{
// The host never publishes a password or verifier. Cache a per-room key only
// in memory. Each proof binds the two SDK identities and fresh join nonces.
class room_key
{
    public:
        room_key() = default;
        room_key( const room_key & ) = delete;
        room_key &operator=( const room_key & ) = delete;
        ~room_key() {
            clear();
        }
        void clear() {
#ifdef _WIN32
            SecureZeroMemory( bytes.data(), bytes.size() );
#endif
            id.clear();
        }
        bool matches( const std::string &room ) const {
            return !id.empty() && id == room;
        }
        bool derive( const std::string &room, const std::string &password ) {
            clear();
#ifdef _WIN32
            if( room.empty() || password.empty() || password.size() > 96 ) {
                return false;
            }
            BCRYPT_ALG_HANDLE alg = nullptr;
            if( BCryptOpenAlgorithmProvider( &alg, BCRYPT_SHA256_ALGORITHM, nullptr,
                                             BCRYPT_ALG_HANDLE_HMAC_FLAG ) != 0 ) {
                return false;
            }
            std::string salt = "CDDA room access v1/" + room;
            const auto result = BCryptDeriveKeyPBKDF2( alg,
                                reinterpret_cast<PUCHAR>( const_cast<char *>( password.data() ) ),
                                static_cast<ULONG>( password.size() ), reinterpret_cast<PUCHAR>( salt.data() ),
                                static_cast<ULONG>( salt.size() ), 600000, bytes.data(), bytes.size(), 0 );
            BCryptCloseAlgorithmProvider( alg, 0 );
            if( result == 0 ) {
                id = room;
                return true;
            }
#endif
            return false;
        }
        std::string proof( const std::string &room, const std::string &host,
                           const std::string &guest ) {
#ifdef _WIN32
            if( !matches( room ) || host.empty() || guest.empty() ) {
                return {};
            }
            BCRYPT_ALG_HANDLE alg = nullptr;
            if( BCryptOpenAlgorithmProvider( &alg, BCRYPT_SHA256_ALGORITHM, nullptr,
                                             BCRYPT_ALG_HANDLE_HMAC_FLAG ) != 0 ) {
                return {};
            }
            BCRYPT_HASH_HANDLE hash = nullptr;
            std::string input = "join\n" + room + "\n" + host + "\n" + guest;
            std::string tag( 32, '\0' );
            const bool ok = BCryptCreateHash( alg, &hash, nullptr, 0, bytes.data(), bytes.size(), 0 ) == 0 &&
                            BCryptHashData( hash, reinterpret_cast<PUCHAR>( input.data() ),
                                            static_cast<ULONG>( input.size() ), 0 ) == 0 &&
                            BCryptFinishHash( hash, reinterpret_cast<PUCHAR>( tag.data() ), 32, 0 ) == 0;
            if( hash ) {
                BCryptDestroyHash( hash );
            }
            BCryptCloseAlgorithmProvider( alg, 0 );
            if( ok ) {
                return tag;
            }
#endif
            return {};
        }
        bool accepts( const std::string &room, const std::string &host, const std::string &guest,
                      std::string_view received ) {
            if( received.size() != 32 ) {
                return false;
            }
            const auto expected = proof( room, host, guest );
            if( expected.size() != received.size() ) {
                return false;
            }
            unsigned diff = 0;
            for( size_t i = 0; i < received.size(); ++i ) {
                diff |= static_cast<unsigned char>( received[i] ^ expected[i] );
            }
            return diff == 0;
        }
    private:
        std::string id;
        std::array<unsigned char, 32> bytes{};
};
}
