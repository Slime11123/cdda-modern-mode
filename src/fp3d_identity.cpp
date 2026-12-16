#include "fp3d_identity.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#endif

namespace fp3d_identity
{
namespace
{
constexpr std::string_view digits = "0123456789abcdef";

#ifdef _WIN32
std::string hex( const unsigned char *data, size_t count )
{
    std::string result;
    result.reserve( count * 2 );
    for( size_t i = 0; i < count; ++i ) {
        result += digits[data[i] >> 4];
        result += digits[data[i] & 15];
    }
    return result;
}

bool decode( std::string_view text, unsigned char *out, size_t count )
{
    if( text.size() != count * 2 ) {
        return false;
    }
    for( size_t i = 0; i < count; ++i ) {
        const auto a = digits.find( text[2 * i] );
        const auto b = digits.find( text[2 * i + 1] );
        if( a == digits.npos || b == digits.npos ) {
            return false;
        }
        out[i] = static_cast<unsigned char>( 16 * a + b );
    }
    return true;
}

struct algorithm {
    BCRYPT_ALG_HANDLE handle = nullptr;
    explicit algorithm( LPCWSTR name ) {
        BCryptOpenAlgorithmProvider( &handle, name, nullptr, 0 );
    }
    ~algorithm() {
        if( handle ) {
            BCryptCloseAlgorithmProvider( handle, 0 );
        }
    }
};

using digest = std::array<unsigned char, 32>;
bool hash( const std::string &text, digest &out )
{
    algorithm alg( BCRYPT_SHA256_ALGORITHM );
    return alg.handle && !text.empty() && text.size() <= 4096 &&
           BCryptHash( alg.handle, nullptr, 0,
                       reinterpret_cast<PUCHAR>( const_cast<char *>( text.data() ) ),
                       static_cast<ULONG>( text.size() ), out.data(), out.size() ) == 0;
}

// Publish only a complete file. A concurrent creator wins without replacing an existing identity.
bool publish( const std::filesystem::path &file, const void *data, DWORD size )
{
    const std::string suffix = uuid();
    if( suffix.empty() ) {
        return false;
    }
    auto temp = file;
    temp += "." + suffix + ".tmp";
    HANDLE handle = CreateFileW( temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                 FILE_ATTRIBUTE_NORMAL, nullptr );
    if( handle == INVALID_HANDLE_VALUE ) {
        return false;
    }
    DWORD written = 0;
    const bool ok = WriteFile( handle, data, size, &written, nullptr ) &&
                    written == size && FlushFileBuffers( handle );
    CloseHandle( handle );
    if( ok && MoveFileExW( temp.c_str(), file.c_str(), MOVEFILE_WRITE_THROUGH ) ) {
        return true;
    }
    DeleteFileW( temp.c_str() );
    return false;
}

bool generate( BCRYPT_ALG_HANDLE alg, const std::filesystem::path &file )
{
    BCRYPT_KEY_HANDLE key = nullptr;
    if( BCryptGenerateKeyPair( alg, &key, 256, 0 ) != 0 ) {
        return false;
    }
    std::array<unsigned char, sizeof( BCRYPT_ECCKEY_BLOB ) + 96> bytes{};
    DATA_BLOB raw{ 0, bytes.data() };
    DATA_BLOB sealed{};
    const bool ok = BCryptFinalizeKeyPair( key, 0 ) == 0 &&
                    BCryptExportKey( key, nullptr, BCRYPT_ECCPRIVATE_BLOB, bytes.data(), bytes.size(),
                                     &raw.cbData, 0 ) == 0 &&
                    CryptProtectData( &raw, L"CDDA multiplayer", nullptr, nullptr, nullptr,
                                      CRYPTPROTECT_UI_FORBIDDEN, &sealed );
    BCryptDestroyKey( key );
    SecureZeroMemory( bytes.data(), bytes.size() );
    const bool saved = ok && publish( file, sealed.pbData, sealed.cbData );
    LocalFree( sealed.pbData );
    return saved;
}
#endif
}

credential::~credential()
{
    clear();
}

void credential::clear()
{
#ifdef _WIN32
    if( key ) {
        BCryptDestroyKey( key );
        key = nullptr;
    }
#endif
    public_id.clear();
}

bool valid_uuid( std::string_view text )
{
    if( text.size() != 36 || text[14] != '4' ||
        std::string_view( "89ab" ).find( text[19] ) == text.npos ) {
        return false;
    }
    for( size_t i = 0; i < text.size(); ++i ) {
        const bool separator = i == 8 || i == 13 || i == 18 || i == 23;
        if( separator ? text[i] != '-' : digits.find( text[i] ) == text.npos ) {
            return false;
        }
    }
    return true;
}

#ifdef _WIN32
std::string uuid()
{
    std::array<unsigned char, 16> bytes{};
    if( BCryptGenRandom( nullptr, bytes.data(), bytes.size(), BCRYPT_USE_SYSTEM_PREFERRED_RNG ) != 0 ) {
        return {};
    }
    bytes[6] = ( bytes[6] & 15 ) | 64;
    bytes[8] = ( bytes[8] & 63 ) | 128;
    std::string result = hex( bytes.data(), bytes.size() );
    for( size_t offset : { 8, 13, 18, 23 } ) {
        result.insert( offset, 1, '-' );
    }
    return result;
}

std::string world_uuid( const std::filesystem::path &world )
{
    if( world.empty() ) {
        return {};
    }
    const auto path = world / "multiplayer.uuid";
    std::error_code ec;
    if( !std::filesystem::exists( path, ec ) && !ec ) {
        const auto id = uuid();
        if( !id.empty() ) {
            publish( path, id.data(), static_cast<DWORD>( id.size() ) );
        }
    }
    std::ifstream in( path, std::ios::binary );
    std::string id( 36, ' ' );
    if( in.read( id.data(), id.size() ) && in.peek() == EOF && valid_uuid( id ) ) {
        return id;
    }
    return {};
}

bool credential::open( const std::filesystem::path &directory )
{
    clear();
    algorithm alg( BCRYPT_ECDSA_P256_ALGORITHM );
    if( !alg.handle || directory.empty() ) {
        return false;
    }
    const auto file = directory / "multiplayer.key";
    std::error_code ec;
    if( !std::filesystem::exists( file, ec ) && !ec ) {
        generate( alg.handle, file );
    }
    // Fail closed on unreadable or corrupt credentials. Never regenerate over a saved key.
    std::ifstream in( file, std::ios::binary | std::ios::ate );
    const auto length = in.tellg();
    if( length <= 0 || length > 4096 ) {
        return false;
    }
    std::vector<unsigned char> bytes( static_cast<size_t>( length ) );
    DATA_BLOB sealed{ static_cast<DWORD>( bytes.size() ), bytes.data() };
    DATA_BLOB raw{};
    if( !in.seekg( 0 ).read( reinterpret_cast<char *>( bytes.data() ), length ) ||
        !CryptUnprotectData( &sealed, nullptr, nullptr, nullptr, nullptr,
                             CRYPTPROTECT_UI_FORBIDDEN, &raw ) ) {
        return false;
    }
    const bool imported = BCryptImportKeyPair( alg.handle, nullptr, BCRYPT_ECCPRIVATE_BLOB, &key,
                          raw.pbData, raw.cbData, 0 ) == 0;
    SecureZeroMemory( raw.pbData, raw.cbData );
    LocalFree( raw.pbData );
    std::array<unsigned char, sizeof( BCRYPT_ECCKEY_BLOB ) + 64> pub{};
    ULONG written = 0;
    if( !imported || BCryptExportKey( key, nullptr, BCRYPT_ECCPUBLIC_BLOB, pub.data(), pub.size(),
                                     &written, 0 ) != 0 || written != pub.size() ) {
        clear();
        return false;
    }
    public_id = hex( pub.data() + sizeof( BCRYPT_ECCKEY_BLOB ), 64 );
    return true;
}

std::string credential::sign( const std::string &transcript ) const
{
    digest h{};
    std::array<unsigned char, 64> sig{};
    ULONG written = 0;
    if( key && hash( transcript, h ) &&
        BCryptSignHash( key, nullptr, h.data(), h.size(), sig.data(), sig.size(), &written, 0 ) == 0 &&
        written == sig.size() ) {
        return hex( sig.data(), sig.size() );
    }
    return {};
}

bool verify( std::string_view id, const std::string &transcript, std::string_view signature )
{
    struct public_blob {
        BCRYPT_ECCKEY_BLOB header{ BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32 };
        unsigned char coordinates[64]{};
    } pub;
    std::array<unsigned char, 64> sig{};
    digest h{};
    if( !decode( id, pub.coordinates, 64 ) || !decode( signature, sig.data(), sig.size() ) ||
        !hash( transcript, h ) ) {
        return false;
    }
    algorithm alg( BCRYPT_ECDSA_P256_ALGORITHM );
    BCRYPT_KEY_HANDLE key = nullptr;
    if( !alg.handle || BCryptImportKeyPair( alg.handle, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key,
                                            reinterpret_cast<PUCHAR>( &pub ), sizeof( pub ), 0 ) != 0 ) {
        return false;
    }
    const bool valid = BCryptVerifySignature( key, nullptr, h.data(), h.size(), sig.data(),
                       sig.size(), 0 ) == 0;
    BCryptDestroyKey( key );
    return valid;
}
#else
std::string uuid() { return {}; }
std::string world_uuid( const std::filesystem::path & ) { return {}; }
bool credential::open( const std::filesystem::path & ) { return false; }
std::string credential::sign( const std::string & ) const { return {}; }
bool verify( std::string_view, const std::string &, std::string_view ) { return false; }
#endif
}
