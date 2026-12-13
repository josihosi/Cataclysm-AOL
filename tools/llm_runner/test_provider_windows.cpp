// Windows CreateProcess does not interpret the test provider's Python shebang.
// Keep the original runner path as argv[1], just as a POSIX script would see it.
#include <process.h>
#include <vector>

int main( int argc, char **argv )
{
    std::vector<const char *> args{ "python", "tests/npc_chat_providers.py" };
    args.insert( args.end(), argv + 1, argv + argc );
    args.push_back( nullptr );
    return static_cast<int>( _spawnvp( _P_WAIT, "python", args.data() ) );
}
