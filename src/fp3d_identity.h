#pragma once
#include <filesystem>
#include <string>
#include <string_view>

namespace fp3d_identity
{
// Opaque, user-scoped signing key. Only the public P-256 coordinates go on the wire.
class credential
{
    public:
        credential() = default;
        credential( const credential & ) = delete;
        credential &operator=( const credential & ) = delete;
        ~credential();
        bool open( const std::filesystem::path &directory );
        void clear();
        const std::string &id() const {
            return public_id;
        }
        std::string sign( const std::string &transcript ) const;
    private:
        void *key = nullptr;
        std::string public_id;
};

bool verify( std::string_view id, const std::string &transcript, std::string_view signature );
std::string uuid();
bool valid_uuid( std::string_view text );
std::string world_uuid( const std::filesystem::path &world );
}
