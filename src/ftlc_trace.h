#pragma once
// Linux x86-64, for a statically linked FTLC executable built with frame pointers.
// Follow only aligned, strictly increasing frames on the calling thread's stack.
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <cstdio>
#include <string>
#include <vector>

namespace ftlc_trace
{
[[gnu::noinline]] inline int capture( void **addresses, int capacity )
{
    pthread_attr_t attr;
    if( pthread_getattr_np( pthread_self(), &attr ) != 0 ) {
        return 0;
    }
    void *base = nullptr;
    size_t size = 0;
    const int err = pthread_attr_getstack( &attr, &base, &size );
    pthread_attr_destroy( &attr );
    if( err || !base || size < 2 * sizeof( uintptr_t ) ) {
        return 0;
    }
    const auto low = reinterpret_cast<uintptr_t>( base );
    auto frame = reinterpret_cast<uintptr_t>( __builtin_frame_address( 0 ) );
    int n = 0;
    while( n < capacity && frame >= low && frame - low <= size - 2 * sizeof( uintptr_t )
           && frame % alignof( uintptr_t ) == 0 ) {
        uintptr_t entry[2];
        memcpy( entry, reinterpret_cast<const void *>( frame ), sizeof( entry ) );
        if( !entry[1] ) {
            break;
        }
        addresses[n++] = reinterpret_cast<void *>( entry[1] );
        if( entry[0] <= frame ) {
            break;
        }
        frame = entry[0];
    }
    return n;
}

// Leave source and symbol resolution to the game's existing addr2line pass.
inline std::vector<std::string> describe( void *const *addresses, int n )
{
    char path[4096];
    const auto length = readlink( "/proc/self/exe", path, sizeof( path ) );
    const std::string name = length > 0 && static_cast<size_t>( length ) < sizeof( path ) ?
                             std::string( path, length ) : std::string( "cataclysm" );
    std::vector<std::string> lines;
    for( int i = 0; i < n; ++i ) {
        char suffix[48];
        std::snprintf( suffix, sizeof( suffix ), "() [%p]", addresses[i] );
        lines.push_back( name + suffix );
    }
    return lines;
}
}
