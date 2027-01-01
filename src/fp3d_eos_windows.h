#pragma once
// Internal to fp3d_eos_lobby.cpp. The SDK snapshots the Windows ROOT store
// during initialization. CertOpenSystemStoreW requests write access, which
// some Windows installations deny even though the same store is readable.
#if defined(_WIN64)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#include <dbghelp.h>

namespace fp3d_eos::windows
{
inline HCERTSTORE WINAPI open_roots( HCRYPTPROV_LEGACY provider, LPCWSTR name )
{
    if( provider == 0 && name && lstrcmpiW( name, L"ROOT" ) == 0 ) {
        return CertOpenStore( CERT_STORE_PROV_SYSTEM_W, 0, 0,
                              CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_OPEN_EXISTING_FLAG |
                              CERT_STORE_READONLY_FLAG, L"ROOT" );
    }
    return CertOpenSystemStoreW( provider, name );
}

// Limit the compatibility binding to the loaded EOS module's import data,
// never the system library or its code. Leave certificate verification, the
// user's trust anchors and other providers alone. Restore before SDK use.
class scoped_root_reader
{
    public:
        explicit scoped_root_reader( ULONG_PTR initialize ) {
            HCERTSTORE normal = CertOpenSystemStoreW( 0, L"ROOT" );
            if( normal ) {
                CertCloseStore( normal, 0 );
                return;
            }
            if( GetLastError() != ERROR_ACCESS_DENIED ) {
                return;
            }
            HMODULE eos = GetModuleHandleW( L"EOSSDK-Win64-Shipping.dll" );
            if( !eos || !initialize ||
                reinterpret_cast<ULONG_PTR>( GetProcAddress( eos, "EOS_Initialize" ) ) != initialize ) {
                return;
            }
            ULONG size = 0;
            auto *imports = static_cast<IMAGE_THUNK_DATA *>( ImageDirectoryEntryToData(
                                eos, TRUE, IMAGE_DIRECTORY_ENTRY_IAT, &size ) );
            if( !imports ) {
                return;
            }
            for( size_t i = 0; i < size / sizeof( *imports ); ++i ) {
                auto &address = imports[i].u1.Function;
                if( address != reinterpret_cast<ULONG_PTR>( &CertOpenSystemStoreW ) ) {
                    continue;
                }
                MEMORY_BASIC_INFORMATION info{};
                if( !VirtualQuery( &address, &info, sizeof( info ) ) || info.AllocationBase != eos ||
                    ( info.Protect != PAGE_READONLY && info.Protect != PAGE_READWRITE ) ) {
                    return;
                }
                entry = reinterpret_cast<void **>( &address );
                rebind( &CertOpenSystemStoreW, &open_roots );
                return;
            }
        }

        scoped_root_reader( const scoped_root_reader & ) = delete;
        scoped_root_reader &operator=( const scoped_root_reader & ) = delete;
        ~scoped_root_reader() {
            if( entry ) {
                rebind( &open_roots, &CertOpenSystemStoreW );
            }
        }

    private:
        void **entry = nullptr;
        using open_store = decltype( &CertOpenSystemStoreW );

        void rebind( open_store expected, open_store replacement ) const {
            DWORD previous = 0;
            if( VirtualProtect( entry, sizeof( *entry ), PAGE_READWRITE, &previous ) ) {
                InterlockedCompareExchangePointer( entry, reinterpret_cast<void *>( replacement ),
                                                   reinterpret_cast<void *>( expected ) );
                DWORD ignored = 0;
                VirtualProtect( entry, sizeof( *entry ), previous, &ignored );
            }
        }
};
} // namespace fp3d_eos::windows
#endif
