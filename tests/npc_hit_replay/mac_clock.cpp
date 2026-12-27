// Optional macOS replay link only. Forward the real calls, sampling their
// returns on the main thread. No per-frame log I/O or gameplay trace.
#if defined(__APPLE__) && defined(HIT_SLEEP_SYMBOL)

#include <SDL3/SDL.h>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <dlfcn.h>
#include <pthread.h>

namespace
{
using micros = std::chrono::microseconds;

int64_t now_us()
{
    return std::chrono::duration_cast<micros>(
               std::chrono::steady_clock::now().time_since_epoch() ).count();
}

struct sample {
    char kind;
    int64_t end;
    int64_t elapsed;
};
sample samples[32768];
size_t used = 0;

void flush_samples()
{
    for( size_t i = 0; i < used; ++i ) {
        const sample &s = samples[i];
        std::fprintf( stderr, "HIT_CLOCK %c %" PRId64 " %" PRId64 "\n", s.kind, s.end, s.elapsed );
    }
}

void record( char kind, int64_t start )
{
    if( !pthread_main_np() ) {
        return;
    }
    const int64_t end = now_us();
    if( !used ) {
        std::atexit( flush_samples );
    }
    if( used >= std::size( samples ) ) {
        std::abort();
    }
    samples[used++] = { kind, end, end - start };
}
} // namespace

extern "C" bool SDL_RenderPresent( SDL_Renderer *renderer )
{
    static const auto present = reinterpret_cast<decltype( &SDL_RenderPresent )>(
                                    dlsym( RTLD_NEXT, "SDL_RenderPresent" ) );
    if( !present ) {
        std::abort();
    }
    const int64_t start = now_us();
    const bool ok = present( renderer );
    record( ok ? 'P' : 'F', start );
    return ok;
}

// The driver gets the symbol from animation.o. Mach-O has one extra
// leading underscore relative to dlsym.
extern "C" void timed_sleep( const std::chrono::nanoseconds & ) asm( HIT_SLEEP_SYMBOL );
extern "C" void timed_sleep( const std::chrono::nanoseconds &delay )
{
    static const auto pause = reinterpret_cast<decltype( &timed_sleep )>(
                                  dlsym( RTLD_NEXT, &HIT_SLEEP_SYMBOL[1] ) );
    if( !pause ) {
        std::abort();
    }
    const int64_t start = now_us();
    pause( delay );
    record( 'S', start );
}

#endif
