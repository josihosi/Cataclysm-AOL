#include "bandit_live_world_probe.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <map>
#include <tuple>
#include <string>
#include <utility>
#include <sys/stat.h>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "char8_t-remediation/char8_t-remediation.h"
#include "json.h"
#include "json_loader.h"
#include "platform_win.h"
#include "avatar.h"
#include "calendar.h"
#include "game.h"
#include "map.h"
#include "monster.h"
#include "mtype.h"

namespace
{
thread_local bandit_live_world_probe::session *active_session = nullptr;
thread_local std::size_t loaded_covert_member_depth = 0;

struct stream_file_stamp {
    std::uint64_t device = 0;
    std::uint64_t file = 0;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type modified;
};

bool read_stream_file_stamp( const std::string &path, stream_file_stamp &stamp )
{
#if defined(_WIN32)
    const HANDLE handle = CreateFileW( std::filesystem::path( path ).c_str(),
                                       FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr );
    if( handle == INVALID_HANDLE_VALUE ) {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info;
    const bool success = GetFileInformationByHandle( handle, &info );
    CloseHandle( handle );
    if( !success ) {
        return false;
    }
    stamp.device = info.dwVolumeSerialNumber;
    stamp.file = ( static_cast<std::uint64_t>( info.nFileIndexHigh ) << 32 ) | info.nFileIndexLow;
#else
    struct stat info;
    if( stat( path.c_str(), &info ) != 0 ) {
        return false;
    }
    stamp.device = info.st_dev;
    stamp.file = info.st_ino;
#endif
    std::error_code error;
    stamp.size = std::filesystem::file_size( path, error );
    if( error ) {
        return false;
    }
    stamp.modified = std::filesystem::last_write_time( path, error );
    return !error;
}

struct signal_refusal_state {
    std::string site;
    std::string subject;
    std::string signature;
    bool site_only = false;
};

struct live_transition_stream {
    std::string path;
    std::string run_id;
    std::uint64_t last_sequence = 0;
    bool initialized = false;
    std::uint64_t revision = 0;
    stream_file_stamp stamp;
    // The last complete validated record also detects a truncate-and-regrow
    // which happened between observations on the same file identity.
    std::string last_line;
    std::unordered_map<std::string, bandit_live_world_probe::change_only_transition_state>
    homeward_observations;
    // Fixed-size digests retain only the last refusal per recently changed subject.
    std::vector<signal_refusal_state> signal_refusals;
};

live_transition_stream transition_stream;

std::uint64_t current_process_pid()
{
#if defined(_WIN32)
    return static_cast<std::uint64_t>( _getpid() );
#else
    return static_cast<std::uint64_t>( getpid() );
#endif
}

class sha256
{
    public:
        void update( const char *data, std::size_t size ) {
            for( std::size_t index = 0; index < size; ++index ) {
                block_[used_++] = static_cast<std::uint8_t>( data[index] );
                if( used_ == block_.size() ) {
                    transform();
                    bits_ += 512;
                    used_ = 0;
                }
            }
        }

        std::string finish() {
            const std::uint64_t bits = bits_ + static_cast<std::uint64_t>( used_ ) * 8;
            block_[used_++] = 0x80;
            if( used_ > 56 ) {
                while( used_ < block_.size() ) {
                    block_[used_++] = 0;
                }
                transform();
                used_ = 0;
            }
            while( used_ < 56 ) {
                block_[used_++] = 0;
            }
            for( int shift = 56; shift >= 0; shift -= 8 ) {
                block_[used_++] = static_cast<std::uint8_t>( bits >> shift );
            }
            transform();
            static constexpr char hex[] = "0123456789abcdef";
            std::string result;
            result.reserve( 64 );
            for( const std::uint32_t value : state_ ) {
                for( int shift = 28; shift >= 0; shift -= 4 ) {
                    result.push_back( hex[( value >> shift ) & 0xf] );
                }
            }
            return result;
        }

    private:
        static std::uint32_t rotate_right( const std::uint32_t value, const int shift ) {
            return value >> shift | value << ( 32 - shift );
        }

        void transform() {
            static constexpr std::array<std::uint32_t, 64> round_constants = {{
                    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
                    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
                    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
                    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
                    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
                    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
                    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
                    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
                }
            };
            std::array<std::uint32_t, 64> words = {};
            for( std::size_t index = 0; index < 16; ++index ) {
                words[index] = static_cast<std::uint32_t>( block_[index * 4] ) << 24 |
                               static_cast<std::uint32_t>( block_[index * 4 + 1] ) << 16 |
                               static_cast<std::uint32_t>( block_[index * 4 + 2] ) << 8 |
                               static_cast<std::uint32_t>( block_[index * 4 + 3] );
            }
            for( std::size_t index = 16; index < words.size(); ++index ) {
                const std::uint32_t first = rotate_right( words[index - 15], 7 ) ^
                                            rotate_right( words[index - 15], 18 ) ^ words[index - 15] >> 3;
                const std::uint32_t second = rotate_right( words[index - 2], 17 ) ^
                                             rotate_right( words[index - 2], 19 ) ^ words[index - 2] >> 10;
                words[index] = words[index - 16] + first + words[index - 7] + second;
            }
            std::uint32_t a = state_[0];
            std::uint32_t b = state_[1];
            std::uint32_t c = state_[2];
            std::uint32_t d = state_[3];
            std::uint32_t e = state_[4];
            std::uint32_t f = state_[5];
            std::uint32_t g = state_[6];
            std::uint32_t h = state_[7];
            for( std::size_t index = 0; index < words.size(); ++index ) {
                const std::uint32_t first = rotate_right( e, 6 ) ^ rotate_right( e, 11 ) ^ rotate_right( e, 25 );
                const std::uint32_t choose = ( e & f ) ^ ( ~e & g );
                const std::uint32_t temp_one = h + first + choose + round_constants[index] + words[index];
                const std::uint32_t second = rotate_right( a, 2 ) ^ rotate_right( a, 13 ) ^ rotate_right( a, 22 );
                const std::uint32_t majority = ( a & b ) ^ ( a & c ) ^ ( b & c );
                h = g;
                g = f;
                f = e;
                e = d + temp_one;
                d = c;
                c = b;
                b = a;
                a = temp_one + second + majority;
            }
            state_[0] += a;
            state_[1] += b;
            state_[2] += c;
            state_[3] += d;
            state_[4] += e;
            state_[5] += f;
            state_[6] += g;
            state_[7] += h;
        }

        std::array<std::uint8_t, 64> block_ = {};
        std::array<std::uint32_t, 8> state_ = {{
                0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
            }
        };
        std::uint64_t bits_ = 0;
        std::size_t used_ = 0;
};

std::string hmac_sha256( const std::string &key, const std::string &message )
{
    std::string normalized_key = key;
    if( normalized_key.size() > 64 ) {
        sha256 digest;
        digest.update( normalized_key.data(), normalized_key.size() );
        normalized_key = digest.finish();
    }
    normalized_key.resize( 64, '\0' );
    std::string inner_pad( 64, '\x36' );
    std::string outer_pad( 64, '\x5c' );
    for( std::size_t i = 0; i < 64; ++i ) {
        inner_pad[i] = static_cast<char>( inner_pad[i] ^ normalized_key[i] );
        outer_pad[i] = static_cast<char>( outer_pad[i] ^ normalized_key[i] );
    }
    sha256 inner;
    inner.update( inner_pad.data(), inner_pad.size() );
    inner.update( message.data(), message.size() );
    const std::string inner_digest = inner.finish();
    std::array<std::uint8_t, 32> inner_bytes = {};
    for( std::size_t i = 0; i < inner_bytes.size(); ++i ) {
        unsigned int value = 0;
        std::from_chars( inner_digest.data() + i * 2, inner_digest.data() + i * 2 + 2, value, 16 );
        inner_bytes[i] = static_cast<std::uint8_t>( value );
    }
    sha256 outer;
    outer.update( outer_pad.data(), outer_pad.size() );
    outer.update( reinterpret_cast<const char *>( inner_bytes.data() ), inner_bytes.size() );
    return outer.finish();
}

std::string certification_receipt_facts( const bandit_live_world_probe::transition_event &event )
{
    return event.certification_round_id + "\n" + event.certification_lease_id + "\n" +
           std::to_string( event.certification_save_sequence ) + "\n" +
           event.certification_previous_world_tree_sha256 + "\n" +
           event.certification_previous_world_save_sha256 + "\n" +
           event.certification_current_world_tree_sha256 + "\n" +
           event.certification_current_world_save_sha256 + "\n" +
           std::to_string( event.certification_process_pid );
}

std::string world_tree_sha256( const std::string &world_path )
{
    std::error_code error;
    const std::filesystem::path root = std::filesystem::u8path( world_path );
    if( world_path.empty() || !std::filesystem::is_directory( root, error ) || error ) {
        return "";
    }
    std::vector<std::filesystem::path> files;
    for( std::filesystem::recursive_directory_iterator iterator( root, error ), end;
         !error && iterator != end; iterator.increment( error ) ) {
        const std::filesystem::path relative = iterator->path().lexically_relative( root );
        const bool excluded = std::any_of( relative.begin(), relative.end(), []( const auto & part ) {
            const std::string value = from_u8string( part.u8string() );
            return value == "harness_runs" || value == "cache" || value == "__pycache__" || value == ".git";
        } );
        if( excluded ) {
            if( iterator->is_directory( error ) && !error ) {
                iterator.disable_recursion_pending();
            }
            continue;
        }
        if( iterator->is_regular_file( error ) && !error ) {
            files.push_back( iterator->path() );
        }
    }
    if( error || files.empty() ) {
        return "";
    }
    std::sort( files.begin(), files.end(), [&root]( const auto & lhs, const auto & rhs ) {
        return lhs.lexically_relative( root ).generic_u8string() < rhs.lexically_relative(
                   root ).generic_u8string();
    } );
    sha256 digest;
    static constexpr char domain[] = "caol-world-save:v1\0";
    digest.update( domain, sizeof( domain ) - 1 );
    for( const std::filesystem::path &path : files ) {
        const std::string relative = from_u8string( path.lexically_relative( root ).generic_u8string() );
        std::ifstream input( path, std::ios::binary );
        if( !input ) {
            return "";
        }
        digest.update( relative.data(), relative.size() );
        digest.update( "\0", 1 );
        std::array<char, 8192> bytes = {};
        while( input.good() ) {
            input.read( bytes.data(), bytes.size() );
            digest.update( bytes.data(), static_cast<std::size_t>( input.gcount() ) );
        }
        if( input.bad() ) {
            return "";
        }
        digest.update( "\0", 1 );
    }
    return digest.finish();
}

template<typename Enum>
constexpr std::size_t enum_index( Enum value )
{
    return static_cast<std::size_t>( value );
}

std::int64_t bucket_upper_bound( const std::size_t index )
{
    constexpr std::size_t subdivisions = 64;
    const std::size_t exponent = index / subdivisions;
    const std::size_t subdivision = index % subdivisions;
    const std::uint64_t base = std::uint64_t( 1 ) << exponent;
    std::uint64_t upper = 0;
    if( exponent >= 6 ) {
        upper = base + ( subdivision + 1 ) * ( base >> 6 ) - 1;
    } else {
        const std::uint64_t delta = ( ( subdivision + 1 ) * base - 1 ) / subdivisions;
        upper = base + delta;
    }
    return static_cast<std::int64_t>( std::min<std::uint64_t>(
                                          upper, std::numeric_limits<std::int64_t>::max() ) );
}

bool is_safe_run_id( const std::string_view value )
{
    return !value.empty() && std::all_of( value.begin(), value.end(), []( const unsigned char c ) {
        return std::isalnum( c ) || c == '-' || c == '_' || c == '.';
    } );
}

bool reconcile_transition_stream( const std::string &path, const std::string &run_id )
{
    if( !is_safe_run_id( run_id ) ) {
        transition_stream = {};
        return false;
    }
    std::error_code error;
    if( !std::filesystem::exists( path, error ) ) {
        transition_stream = {};
        if( error ) {
            return false;
        }
        transition_stream.path = path;
        transition_stream.run_id = run_id;
        return true;
    }
    stream_file_stamp stamp;
    if( !read_stream_file_stamp( path, stamp ) ) {
        return false;
    }
    const bool same_file = transition_stream.initialized &&
                           transition_stream.path == path && transition_stream.run_id == run_id &&
                           transition_stream.stamp.device == stamp.device &&
                           transition_stream.stamp.file == stamp.file;
    if( same_file && stamp.size == transition_stream.stamp.size &&
        stamp.modified == transition_stream.stamp.modified ) {
        return true;
    }
    std::ifstream input( path, std::ios::binary );
    if( !input ) {
        return false;
    }
    bool append_only = same_file && stamp.size > transition_stream.stamp.size;
    if( append_only && !transition_stream.last_line.empty() ) {
        const std::streamoff anchor = transition_stream.stamp.size -
                                      transition_stream.last_line.size() - 1;
        input.seekg( anchor );
        std::string line;
        append_only = static_cast<bool>( std::getline( input, line ) ) &&
                      line == transition_stream.last_line;
        bandit_live_world_probe::increment(
            bandit_live_world_probe::counter::transition_stream_bytes_read, line.size() + 1 );
    }
    // Replacement, shrinkage, same-size edits, or an altered boundary must be
    // validated from the beginning.  Normal broker/native appends start at the
    // last validated byte, never at the native writer's last sequence alone.
    live_transition_stream candidate;
    if( append_only ) {
        candidate = transition_stream;
    }
    candidate.revision = transition_stream.revision +
                         ( transition_stream.initialized && !append_only ? 1 : 0 );
    candidate.path = path;
    candidate.run_id = run_id;
    input.clear();
    std::uintmax_t offset = append_only ? transition_stream.stamp.size : 0;
    input.seekg( static_cast<std::streamoff>( offset ) );
    while( offset < stamp.size ) {
        std::string line;
        if( !std::getline( input, line ) || input.eof() || line.empty() ) {
            return false;
        }
        offset += line.size() + 1;
        bandit_live_world_probe::increment(
            bandit_live_world_probe::counter::transition_stream_bytes_read, line.size() + 1 );
        bandit_live_world_probe::increment(
            bandit_live_world_probe::counter::transition_stream_records_validated );
        if( offset > stamp.size ) {
            return false;
        }
        try {
            const JsonObject record = json_loader::from_string( line );
            record.allow_omitted_members();
            const std::uint64_t sequence = record.get_member( "sequence" ).get_uint64();
            if( record.get_int( "schema_version" ) != 1 ||
                record.get_string( "run_id" ) != run_id ||
                candidate.last_sequence == std::numeric_limits<std::uint64_t>::max() ||
                sequence != candidate.last_sequence + 1 ) {
                return false;
            }
            candidate.last_sequence = sequence;
        } catch( const JsonError & ) {
            return false;
        }
        candidate.last_line = std::move( line );
    }
    candidate.stamp = stamp;
    candidate.initialized = true;
    transition_stream = std::move( candidate );
    return true;
}

bool live_transition_stream_enabled()
{
    const char *const path_value = std::getenv( "OPENCLAW_HARNESS_TRANSITION_EVENT_PATH" );
    const char *const run_id_value = std::getenv( "OPENCLAW_HARNESS_RUN_ID" );
    if( path_value == nullptr || path_value[0] == '\0' || run_id_value == nullptr ||
        run_id_value[0] == '\0' ) {
        transition_stream = {};
        return false;
    }
    const std::string path( path_value );
    const std::string run_id( run_id_value );
    return reconcile_transition_stream( path, run_id );
}

void write_scout_homeward_observation( JsonOut &json,
                                       const bandit_live_world_probe::scout_homeward_observation &read,
                                       const bool include_moves )
{
    const auto optional_bool = [&json]( const char *name, const std::optional<bool> value ) {
        if( value ) {
            json.member( name, *value );
        }
    };
    json.start_object();
    json.member( "entrypoint", read.entrypoint );
    json.member( "outing_kind", read.outing_kind );
    json.member( "owner_before", read.owner_before );
    json.member( "handoff_epoch_before", read.handoff_epoch_before );
    json.member( "outing_member_count", read.outing_member_count );
    json.member( "cursor_present", read.cursor_present );
    json.member( "handoff_active", read.handoff_active );
    json.member( "crossing_pending", read.crossing_pending );
    json.member( "handoff_member_count", read.handoff_member_count );
    if( !read.action.empty() ) {
        json.member( "action", read.action );
    }
    optional_bool( "relationship_present", read.relationship_present );
    optional_bool( "route_found", read.route_found );
    optional_bool( "route_safe", read.route_safe );
    optional_bool( "next_step_cohesive", read.next_step_cohesive );
    optional_bool( "next_center_in_bounds", read.next_center_in_bounds );
    optional_bool( "ordinary_local_reentry", read.ordinary_local_reentry );
    if( !read.next_step_ms.empty() ) {
        json.member( "next_step_absolute_ms", read.next_step_ms );
    }
    optional_bool( "next_step_passable", read.next_step_passable );
    optional_bool( "next_step_occupied", read.next_step_occupied );
    optional_bool( "next_step_dangerous", read.next_step_dangerous );
    optional_bool( "plan_invoked", read.plan_invoked );
    optional_bool( "plan_valid", read.plan_valid );
    if( !read.commit_result.empty() ) {
        json.member( "commit_result", read.commit_result );
    }
    json.member( "members" );
    json.start_array();
    for( const auto &member : read.members ) {
        json.start_object();
        json.member( "npc_id", member.npc_id );
        json.member( "found", member.found );
        if( member.found ) {
            json.member( "loaded", member.loaded );
            json.member( "active", member.active );
            json.member( "in_bounds", member.in_bounds );
            json.member( "dead", member.dead );
            json.member( "sleeping", member.sleeping );
            json.member( "cannot_move", member.cannot_move );
            json.member( "movement_impaired", member.movement_impaired );
            json.member( "travelling", member.travelling );
            json.member( "has_destination", member.has_destination );
            json.member( "mission", member.mission );
            json.member( "has_moves", member.moves > 0 );
            if( include_moves ) {
                json.member( "moves_before", member.moves );
                if( member.moves_after ) {
                    json.member( "moves_after", *member.moves_after );
                }
            }
            json.member( "absolute_ms", member.position_ms );
            json.member( "absolute_omt", member.position_omt );
            json.member( "goal_omt", member.goal_omt );
            if( !member.position_after_ms.empty() ) {
                json.member( "position_after_absolute_ms", member.position_after_ms );
            }
            if( !member.next_omt.empty() ) {
                json.member( "next_omt", member.next_omt );
            }
            json.member( "local_path_length", member.local_path_size );
            json.member( "omt_path_length", member.omt_path_size );
        }
        optional_bool( "selected", member.selected );
        optional_bool( "boundary_selected", member.boundary_selected );
        optional_bool( "assembly_selected", member.assembly_selected );
        optional_bool( "ingress_selected", member.ingress_selected );
        if( !member.boundary_departure_ms.empty() ) {
            json.member( "boundary_departure_absolute_ms", member.boundary_departure_ms );
        }
        if( !member.transfer_position_ms.empty() ) {
            json.member( "transfer_position_absolute_ms", member.transfer_position_ms );
        }
        json.end_object();
    }
    json.end_array();
    json.end_object();
}

// Share the recorded payload with refusal comparison. The comparison omits the
// diagnostic clock and numeric sample-clock suffix, retaining physical identity.
void write_staffed_camp_signal_read( JsonOut &json,
                                    const bandit_live_world_probe::transition_event &event,
                                    const bool include_game_clock )
{
    json.start_object();
    const auto identity = []( const char *name ) {
        const char *value = std::getenv( name );
        return value == nullptr ? "" : std::string( value );
    };
    json.member( "identity" );
    json.start_object();
    json.member( "run_id", transition_stream.run_id );
    json.member( "scenario", identity( "OPENCLAW_HARNESS_SCENARIO" ) );
    json.member( "source_sha256", identity( "OPENCLAW_HARNESS_RUNTIME_SOURCE_SHA256" ) );
    json.member( "executable_sha256", identity( "OPENCLAW_HARNESS_EXECUTABLE_SHA256" ) );
    json.member( "binding_id", identity( "OPENCLAW_HARNESS_BINDING_ID" ) );
    json.end_object();
    json.member( "observer" );
    json.start_object();
    json.member( "id", event.observer_id );
    json.member( "home", event.observer_home );
    json.member( "at_home", event.observer_at_home );
    json.member( "eligible", event.observer_eligible );
    json.member( "capability" );
    json.start_object();
    json.member( "kind", event.observer_capability );
    json.end_object();
    json.end_object();
    json.member( "camp" );
    json.start_object();
    json.member( "id", event.site_id );
    json.member( "omt", event.camp_omt );
    json.end_object();
    json.member( "channel" );
    json.start_object();
    json.member( "kind", event.signal_channel );
    json.end_object();
    json.member( "source" );
    json.start_object();
    json.member( "omt", event.source_omt );
    json.member( "intensity", event.source_intensity );
    json.end_object();
    json.member( "range" );
    json.start_object();
    json.member( "actual", event.range_actual );
    json.member( "cap", event.range_cap );
    json.end_object();
    json.member( "line_of_sight" );
    json.start_object();
    json.member( "result", event.line_of_sight );
    json.end_object();
    json.member( "elevation" );
    json.start_object();
    json.member( "delta", event.elevation_delta );
    json.end_object();
    json.member( "weather" );
    json.start_object();
    json.member( "summary", event.weather );
    json.end_object();
    json.member( "visibility" );
    json.start_object();
    json.member( "inputs" );
    json.start_object();
    json.member( "sight_points", event.visibility_input );
    json.end_object();
    json.member( "result", event.visibility_result );
    json.end_object();
    json.member( "observation_clocks" );
    json.start_object();
    if( include_game_clock ) {
        json.member( "game_minutes", event.game_minutes );
    }
    json.member( "emitted_minutes", event.emitted_minutes );
    json.member( "observed_minutes", event.observed_minutes );
    // Refusal deduplication tracks the physical source, not each advancing
    // sample clock. The emitted receipt still retains the exact sample ID.
    std::string sample_id = event.source_sample_id;
    const std::size_t suffix = sample_id.rfind( '#' );
    if( !include_game_clock && suffix != std::string::npos && suffix + 1 < sample_id.size() &&
        std::all_of( sample_id.begin() + suffix + 1, sample_id.end(), []( char c ) {
        return c >= '0' && c <= '9';
    } ) ) {
        sample_id.erase( suffix );
    }
    json.member( "sample_id", sample_id );
    json.member( "uncertainty_radius_omt", event.uncertainty_radius_omt );
    json.end_object();
    json.member( "lead" );
    json.start_object();
    json.member( "id", event.lead_id );
    json.end_object();
    json.member( "outcome" );
    json.start_object();
    json.member( "kind", event.lead_outcome );
    json.end_object();
    json.member( "work" );
    json.start_object();
    json.member( "reads", event.work_reads );
    json.member( "callbacks", event.work_callbacks );
    json.end_object();
    json.member( "persistence" );
    json.start_object();
    json.member( "site_id", event.persistence_site_id );
    json.member( "lead_id", event.persistence_lead_id );
    json.member( "lead_count_before", event.persistence_lead_count_before );
    json.member( "lead_count_after", event.persistence_lead_count_after );
    json.member( "lead_hash_before", event.persistence_lead_hash_before );
    json.member( "lead_hash_after", event.persistence_lead_hash_after );
    json.end_object();
    json.member( "drive_response" );
    json.start_object();
    json.member( "before", event.drive_state_before );
    json.member( "after", event.drive_state_after );
    json.end_object();
    json.end_object();
}

bool nonmutating_signal_refusal( const bandit_live_world_probe::transition_event &event )
{
    return event.domain == "bandit_live_world" &&
           event.transition == "staffed_camp_signal_read" && event.has_staffed_camp_signal_read &&
           event.outcome == "bounded" && event.lead_outcome == "no_new_lead" &&
           !event.scout_homeward && !event.has_staffed_camp_signal_aging &&
           event.fixture_actor_id.empty() && event.certification_round_id.empty() &&
           event.persistence_lead_count_before >= 0 &&
           event.persistence_lead_count_before == event.persistence_lead_count_after &&
           !event.persistence_lead_hash_before.empty() &&
           event.persistence_lead_hash_before == event.persistence_lead_hash_after &&
           !event.drive_state_before.empty() && event.drive_state_before == event.drive_state_after;
}

signal_refusal_state signal_refusal_context(
    const bandit_live_world_probe::transition_event &event )
{
    std::ostringstream subject;
    JsonOut key( subject );
    key.start_array();
    key.write( event.site_id );
    key.write( event.signal_channel );
    key.write( event.source_omt );
    key.end_array();
    std::ostringstream context;
    JsonOut json( context );
    json.start_array();
    json.write( event.domain );
    json.write( event.transition );
    json.write( event.outcome );
    json.write( event.site_id );
    json.write( event.operation_id );
    json.write( event.target_lead_id );
    json.write( event.target_lead_revision );
    json.write( event.generation );
    json.write( event.handoff_epoch );
    json.write( event.simulation_owner );
    json.write( event.previous_phase );
    json.write( event.new_phase );
    json.write( event.reason );
    json.write( event.actor_ids );
    write_staffed_camp_signal_read( json, event, false );
    json.end_array();
    const auto digest = []( const std::string &text ) {
        sha256 hash;
        hash.update( text.data(), text.size() );
        return hash.finish();
    };
    return { digest( event.site_id ), digest( subject.str() ), digest( context.str() ),
             event.signal_channel.empty() && event.source_omt.empty() };
}

bool append_live_transition_event( const bandit_live_world_probe::transition_event &event )
{
    if( !live_transition_stream_enabled() ||
        transition_stream.last_sequence == std::numeric_limits<std::uint64_t>::max() ) {
        return false;
    }
    std::ofstream output( transition_stream.path, std::ios::app );
    if( !output ) {
        return false;
    }
    const std::uint64_t sequence = transition_stream.last_sequence + 1;
    JsonOut json( output );
    json.start_object();
    json.member( "schema_version", 1 );
    json.member( "sequence", sequence );
    json.member( "run_id", transition_stream.run_id );
    if( event.game_minutes >= 0 ) {
        json.member( "game_minutes", event.game_minutes );
    }
    if( !event.domain.empty() ) {
        json.member( "domain", event.domain );
    }
    if( !event.transition.empty() ) {
        json.member( "transition", event.transition );
    }
    if( !event.outcome.empty() ) {
        json.member( "outcome", event.outcome );
    }
    if( !event.site_id.empty() ) {
        json.member( "site_id", event.site_id );
    }
    if( !event.operation_id.empty() ) {
        json.member( "operation_id", event.operation_id );
    }
    if( !event.target_lead_id.empty() ) {
        json.member( "target_lead_id", event.target_lead_id );
    }
    if( event.target_lead_revision > 0 ) {
        json.member( "target_lead_revision", event.target_lead_revision );
    }
    if( event.generation > 0 ) {
        json.member( "generation", event.generation );
    }
    if( event.handoff_epoch >= 0 ) {
        json.member( "handoff_epoch", event.handoff_epoch );
    }
    if( !event.simulation_owner.empty() ) {
        json.member( "simulation_owner", event.simulation_owner );
    }
    if( !event.previous_phase.empty() ) {
        json.member( "previous_state", event.previous_phase );
    }
    if( !event.new_phase.empty() ) {
        json.member( "new_state", event.new_phase );
    }
    if( !event.reason.empty() ) {
        json.member( "reason", event.reason );
    }
    if( !event.actor_ids.empty() ) {
        json.member( "actor_ids" );
        json.start_array();
        for( const std::int64_t actor_id : event.actor_ids ) {
            json.write( actor_id );
        }
        json.end_array();
    }
    if( event.turn >= 0 ) {
        json.member( "turn", event.turn );
    }
    if( event.scout_homeward ) {
        json.member( "scout_homeward" );
        write_scout_homeward_observation( json, *event.scout_homeward, true );
    }
    if( !event.fixture_actor_id.empty() ) {
        json.member( "fixture_actor_id", event.fixture_actor_id );
        json.member( "lifecycle_event", event.lifecycle_event );
        json.member( "monster_type", event.monster_type );
        json.member( "absolute_position", event.absolute_position );
        json.member( "relative_position", event.relative_position );
        json.member( "hitpoints", event.hitpoints );
        json.member( "dead", event.dead );
        json.member( "visible", event.visible );
    }
    if( !event.certification_round_id.empty() ) {
        json.member( "certification_save_receipt" );
        json.start_object();
        json.member( "round_id", event.certification_round_id );
        json.member( "event_stream_id", transition_stream.run_id );
        json.member( "lease_id", event.certification_lease_id );
        json.member( "process_pid", event.certification_process_pid );
        json.member( "save_sequence", event.certification_save_sequence );
        json.member( "previous_world_tree_sha256", event.certification_previous_world_tree_sha256 );
        json.member( "previous_world_save_sha256", event.certification_previous_world_save_sha256 );
        json.member( "current_world_tree_sha256", event.certification_current_world_tree_sha256 );
        json.member( "current_world_save_sha256", event.certification_current_world_save_sha256 );
        json.member( "proof", event.certification_proof );
        json.end_object();
    }
    if( event.has_staffed_camp_signal_read ) {
        json.member( "staffed_camp_signal_read" );
        write_staffed_camp_signal_read( json, event, true );
        if( nonmutating_signal_refusal( event ) ) {
            json.member( "diagnostic_capture" );
            json.start_object();
            json.member( "mode", "change_only_nonmutating_refusals" );
            json.member( "emission_clock_repeats_may_be_omitted", true );
            json.member( "continuous_coverage", false );
            json.member( "subject_scope", "camp_channel_source" );
            json.member( "remembered_subject_limit", bandit_live_world_probe::max_transition_events );
            json.member( "eviction", "old_context_may_be_reemitted" );
            json.end_object();
        }
    }
    if( event.has_staffed_camp_signal_aging ) {
        json.member( "staffed_camp_signal_aging" );
        json.start_object();
        const auto identity = []( const char *name ) {
            const char *value = std::getenv( name );
            return value == nullptr ? "" : std::string( value );
        };
        json.member( "identity" );
        json.start_object();
        json.member( "run_id", transition_stream.run_id );
        json.member( "scenario", identity( "OPENCLAW_HARNESS_SCENARIO" ) );
        json.member( "source_sha256", identity( "OPENCLAW_HARNESS_RUNTIME_SOURCE_SHA256" ) );
        json.member( "executable_sha256", identity( "OPENCLAW_HARNESS_EXECUTABLE_SHA256" ) );
        json.member( "binding_id", identity( "OPENCLAW_HARNESS_BINDING_ID" ) );
        json.end_object();
        json.member( "camp" );
        json.start_object();
        json.member( "id", event.site_id );
        json.member( "omt", event.camp_omt );
        json.end_object();
        json.member( "lead" );
        json.start_object();
        json.member( "id", event.aging_lead_id );
        json.member( "channel", event.aging_channel );
        json.member( "source_omt", event.aging_source_omt );
        json.member( "source_key", event.aging_source_key );
        json.end_object();
        json.member( "previous" );
        json.start_object();
        json.member( "last_seen_minutes", event.aging_previous_last_seen_minutes );
        json.member( "age_minutes", event.aging_previous_age_minutes );
        json.member( "status", event.aging_previous_status );
        json.end_object();
        json.member( "result" );
        json.start_object();
        json.member( "last_seen_minutes", event.aging_result_last_seen_minutes );
        json.member( "age_minutes", event.aging_result_age_minutes );
        json.member( "status", event.aging_result_status );
        json.member( "expired_removed", event.aging_expired_removed );
        json.end_object();
        json.member( "persistence" );
        json.start_object();
        json.member( "lead_set_hash_before", event.aging_lead_set_hash_before );
        json.member( "lead_set_hash_after", event.aging_lead_set_hash_after );
        json.end_object();
        json.member( "drive_response" );
        json.start_object();
        json.member( "before", event.aging_drive_state_before );
        json.member( "after", event.aging_drive_state_after );
        json.end_object();
        json.end_object();
    }
    json.end_object();
    output << '\n';
    output.flush();
    if( !output ) {
        return false;
    }
    // Reconcile this complete native record along with any broker append on
    // the next observation; advancing only the sequence would skip validation
    // of intervening records or make the byte watermark inconsistent.
    return true;
}
} // namespace

namespace bandit_live_world_probe
{
void bounded_latency_histogram::add( const std::int64_t nanoseconds ) noexcept
{
    const std::uint64_t value = static_cast<std::uint64_t>( std::max<std::int64_t>( 0,
                                nanoseconds ) );
    if( count_ == 0 ) {
        minimum_ns_ = static_cast<std::int64_t>( value );
    } else {
        minimum_ns_ = std::min<std::int64_t>( minimum_ns_, static_cast<std::int64_t>( value ) );
    }
    maximum_ns_ = std::max<std::int64_t>( maximum_ns_, static_cast<std::int64_t>( value ) );
    if( std::numeric_limits<std::uint64_t>::max() - total_ns_ < value ) {
        total_ns_ = std::numeric_limits<std::uint64_t>::max();
        overflow_ = true;
    } else {
        total_ns_ += value;
    }
    if( count_ == std::numeric_limits<std::uint64_t>::max() ) {
        overflow_ = true;
    } else {
        ++count_;
    }

    if( value == 0 ) {
        if( zero_count_ == std::numeric_limits<std::uint64_t>::max() ) {
            overflow_ = true;
        } else {
            ++zero_count_;
        }
        return;
    }

    std::size_t exponent = 0;
    for( std::uint64_t shifted = value; shifted > 1; shifted >>= 1 ) {
        ++exponent;
    }
    const std::uint64_t base = std::uint64_t( 1 ) << exponent;
    const std::uint64_t delta = value - base;
    const std::size_t subdivision = exponent >= 6 ?
                                    static_cast<std::size_t>( delta / ( base >> 6 ) ) :
                                    static_cast<std::size_t>( delta * subdivisions / base );
    const std::size_t index = exponent * subdivisions +
                              std::min<std::size_t>( subdivision, subdivisions - 1 );
    if( index >= buckets_.size() || buckets_[index] == std::numeric_limits<std::uint32_t>::max() ) {
        overflow_ = true;
    } else {
        ++buckets_[index];
    }
}

latency_summary bounded_latency_histogram::summarize() const noexcept
{
    latency_summary result;
    result.count = count_;
    result.total_ns = total_ns_;
    result.minimum_ns = minimum_ns_;
    result.maximum_ns = maximum_ns_;
    result.overflow = overflow_;
    if( count_ == 0 ) {
        return result;
    }

    const auto percentile = [this]( const std::uint64_t numerator ) {
        const std::uint64_t rank = numerator * ( count_ / 100 ) +
                                   ( numerator * ( count_ % 100 ) + 99 ) / 100;
        std::uint64_t cumulative = zero_count_;
        if( cumulative >= rank ) {
            return std::int64_t( 0 );
        }
        for( std::size_t index = 0; index < buckets_.size(); ++index ) {
            cumulative += buckets_[index];
            if( cumulative >= rank ) {
                return std::min<std::int64_t>( bucket_upper_bound( index ), maximum_ns_ );
            }
        }
        return maximum_ns_;
    };
    result.p50_ns = percentile( 50 );
    result.p95_ns = percentile( 95 );
    result.p99_ns = percentile( 99 );
    return result;
}

struct session::timing_state {
    std::array<bounded_latency_histogram, section_count> inclusive;
    std::array<bounded_latency_histogram, section_count> self;
};

session::session( const collection_mode mode, const std::size_t expected_samples,
                  const std::size_t expected_sites )
{
    previous_ = active_session;
    result_.timings_collected = mode == collection_mode::timings;
    result_.site_services_collected = mode == collection_mode::site_services;
    result_.transition_events_collected = mode == collection_mode::transition_events;
    if( result_.timings_collected ) {
        timing_state_ = std::make_unique<timing_state>();
    }
    ( void )expected_samples;
    if( result_.site_services_collected && expected_sites > 0 ) {
        result_.site_services.reserve( expected_sites );
        site_service_indices_.reserve( expected_sites );
    }
    if( result_.transition_events_collected ) {
        result_.transition_events.reserve( max_transition_events );
    }
    active_session = this;
}

session::~session()
{
    assert( active_session == this );
    assert( stack_depth_ == 0 );
    active_session = previous_;
}

void session::set_overmap_request_target( const int x, const int y ) noexcept
{
    overmap_request_target_ = {{ x, y }};
    overmap_request_started_ = false;
}

const snapshot &session::result()
{
    if( timing_state_ ) {
        for( std::size_t index = 0; index < section_count; ++index ) {
            result_.sections[index].inclusive = timing_state_->inclusive[index].summarize();
            result_.sections[index].self = timing_state_->self[index].summarize();
        }
    }
    return result_;
}

void session::record_timing( const section target, const std::int64_t inclusive_ns,
                             const std::int64_t self_ns ) noexcept
{
    assert( timing_state_ );
    timing_state_->inclusive[enum_index( target )].add( inclusive_ns );
    timing_state_->self[enum_index( target )].add( self_ns );
}

scoped_section::scoped_section( const section target ) noexcept
{
    session_ = active_session;
    if( session_ == nullptr || !session_->result_.timings_collected ) {
        session_ = nullptr;
        return;
    }
    if( session_->stack_depth_ >= session::max_nested_sections ) {
        session_->result_.stack_overflow = true;
        session_ = nullptr;
        return;
    }

    frame_index_ = session_->stack_depth_;
    session_->stack_[frame_index_] = { target, 0 };
    session_->stack_depth_++;
    started_ = std::chrono::steady_clock::now();
}

scoped_section::~scoped_section()
{
    if( session_ == nullptr ) {
        return;
    }

    const std::int64_t inclusive_ns = std::max<std::int64_t>( 0,
                                      std::chrono::duration_cast<std::chrono::nanoseconds>(
                                          std::chrono::steady_clock::now() - started_ ).count() );
    assert( session_->stack_depth_ == frame_index_ + 1 );
    const session::active_frame frame = session_->stack_[frame_index_];
    session_->stack_depth_--;

    const std::int64_t self_ns = std::max<std::int64_t>( 0, inclusive_ns - frame.child_ns );
    session_->record_timing( frame.target, inclusive_ns, self_ns );

    if( session_->stack_depth_ > 0 ) {
        session_->stack_[session_->stack_depth_ - 1].child_ns += inclusive_ns;
    }
}

scoped_loaded_covert_member::scoped_loaded_covert_member( const bool enabled ) noexcept :
    enabled_( enabled )
{
    if( enabled_ ) {
        ++loaded_covert_member_depth;
    }
}

scoped_loaded_covert_member::~scoped_loaded_covert_member()
{
    if( enabled_ ) {
        assert( loaded_covert_member_depth > 0 );
        --loaded_covert_member_depth;
    }
}

scoped_loaded_covert_local_path_solve::scoped_loaded_covert_local_path_solve() noexcept
{
    if( loaded_covert_member_depth == 0 ) {
        return;
    }
    section_.emplace( section::loaded_covert_local_path_solve );
    increment( counter::loaded_covert_local_path_solves );
}

void increment( const counter target, const std::uint64_t amount )
{
    if( active_session == nullptr ) {
        return;
    }
    active_session->result_.counters[enum_index( target )] += amount;
}

void record_site_service( const std::string &site_id, const site_service target,
                          const std::uint64_t amount )
{
    if( active_session == nullptr || !active_session->result_.site_services_collected ) {
        return;
    }

    std::vector<site_service_record> &records = active_session->result_.site_services;
    const auto existing = active_session->site_service_indices_.find( site_id );
    std::size_t record_index = 0;
    if( existing == active_session->site_service_indices_.end() ) {
        record_index = records.size();
        records.push_back( site_service_record{} );
        records.back().site_id = site_id;
        active_session->site_service_indices_.emplace( records.back().site_id, record_index );
    } else {
        record_index = existing->second;
    }
    records[record_index].counts[enum_index( target )] += amount;
}

bool overmap_request_selected( const int x, const int y ) noexcept
{
    return active_session != nullptr && active_session->result_.transition_events_collected &&
           active_session->overmap_request_target_[0] == x &&
           active_session->overmap_request_target_[1] == y;
}

bool begin_overmap_request( const int x, const int y ) noexcept
{
    if( !overmap_request_selected( x, y ) || active_session->overmap_request_started_ ) {
        return false;
    }
    active_session->overmap_request_started_ = true;
    return true;
}

bool active() noexcept
{
    return active_session != nullptr;
}

bool loaded_covert_member_active() noexcept
{
    return loaded_covert_member_depth > 0;
}

bool transition_events_enabled() noexcept
{
    if( active_session != nullptr && active_session->result_.transition_events_collected ) {
        return true;
    }
    try {
        return live_transition_stream_enabled();
    } catch( ... ) {
        transition_stream = {};
        return false;
    }
}

void record_transition_event( const std::string_view operation_id, const int generation,
                              const std::string_view simulation_owner,
                              const std::string_view previous_phase,
                              const std::string_view new_phase, const std::string_view reason,
                              const int at_minutes )
{
    transition_event event;
    event.operation_id = operation_id;
    event.generation = generation;
    event.simulation_owner = simulation_owner;
    event.previous_phase = previous_phase;
    event.new_phase = new_phase;
    event.reason = reason;
    event.at_minutes = at_minutes;
    event.game_minutes = at_minutes;
    event.domain = "bandit_live_world";
    event.transition = "scout_phase";
    event.outcome = "committed";
    record_live_transition_event( event );
    record_transition_event( std::move( event ) );
}

void record_transition_event( transition_event event )
{
    if( event.reason.empty() ) {
        return;
    }
    event.schema_version = 1;
    if( event.outcome.empty() ) {
        event.outcome = "committed";
    }
    if( event.game_minutes < 0 ) {
        event.game_minutes = event.at_minutes;
    }
    if( active_session == nullptr || !active_session->result_.transition_events_collected ) {
        return;
    }
    if( event.operation_id.size() > max_transition_event_field_length ||
        event.simulation_owner.size() > max_transition_event_field_length ||
        event.previous_phase.size() > max_transition_event_field_length ||
        event.new_phase.size() > max_transition_event_field_length ||
        event.reason.size() > max_transition_event_reason_length ) {
        active_session->result_.dropped_transition_events++;
        return;
    }
    std::vector<transition_event> &events = active_session->result_.transition_events;
    if( events.size() >= max_transition_events ) {
        active_session->result_.dropped_transition_events++;
        return;
    }
    events.push_back( std::move( event ) );
}

void record_signal_dispatch_admission( transition_event event )
{
    // This is diagnostic state only; no admission decision or gameplay cursor
    // consults it.  Bind it to the run and file identity, not to turn/sample IDs.
    static std::string cached_path;
    static std::string cached_run;
    static stream_file_stamp cached_stamp;
    static std::uint64_t cached_revision = 0;
    static std::map<std::string, transition_event> rejected_by_site;
    try {
        if( !live_transition_stream_enabled() ) {
            rejected_by_site.clear();
            return;
        }
        if( cached_path != transition_stream.path || cached_run != transition_stream.run_id ||
            cached_revision != transition_stream.revision ||
            ( transition_stream.initialized &&
              ( cached_stamp.device != transition_stream.stamp.device ||
                cached_stamp.file != transition_stream.stamp.file ||
                cached_stamp.size > transition_stream.stamp.size ) ) ) {
            rejected_by_site.clear();
        }
        cached_path = transition_stream.path;
        cached_run = transition_stream.run_id;
        cached_revision = transition_stream.revision;
        const auto context = []( const transition_event & value ) {
            return std::tie( value.outcome, value.reason, value.operation_id, value.generation,
                             value.simulation_owner, value.handoff_epoch, value.previous_phase,
                             value.new_phase, value.actor_ids );
        };
        const auto previous = rejected_by_site.find( event.site_id );
        if( event.outcome == "rejected" && previous != rejected_by_site.end() &&
            context( previous->second ) == context( event ) ) {
            return;
        }
        if( append_live_transition_event( event ) ) {
            if( event.outcome == "rejected" ) {
                rejected_by_site[event.site_id] = event;
            } else {
                rejected_by_site.erase( event.site_id );
            }
            read_stream_file_stamp( transition_stream.path, cached_stamp );
        }
    } catch( ... ) {
        rejected_by_site.clear();
        transition_stream = {};
    }
}

void record_live_transition_event( transition_event event )
{
    if( event.reason.empty() ) {
        return;
    }
    event.schema_version = 1;
    if( event.outcome.empty() ) {
        event.outcome = "committed";
    }
    if( event.game_minutes < 0 ) {
        event.game_minutes = event.at_minutes;
    }
    try {
        const bool compact = nonmutating_signal_refusal( event );
        signal_refusal_state context;
        if( compact ) {
            if( !live_transition_stream_enabled() ) {
                return;
            }
            context = signal_refusal_context( event );
            const auto &cache = transition_stream.signal_refusals;
            const auto previous = std::find_if( cache.begin(), cache.end(), [&]( const auto &entry ) {
                return entry.subject == context.subject;
            } );
            if( previous != cache.end() && previous->signature == context.signature ) {
                return;
            }
        }
        if( append_live_transition_event( event ) && event.has_staffed_camp_signal_read &&
            live_transition_stream_enabled() ) {
            // Reconcile the successful append before remembering it. Failed writes
            // cannot consume a changed context; run/file replacement resets this cache.
            if( !compact ) {
                context = signal_refusal_context( event );
            }
            auto &cache = transition_stream.signal_refusals;
            // Observer/owner changes belong to a source's context, not a new
            // subject. Site-only refusals (no source or no observer) invalidate
            // prior source contexts; a later source read invalidates that summary.
            cache.erase( std::remove_if( cache.begin(), cache.end(), [&]( const auto &entry ) {
                return entry.subject == context.subject ||
                       ( entry.site == context.site && ( entry.site_only || context.site_only ) );
            } ), cache.end() );
            if( compact ) {
                if( cache.size() == max_transition_events ) {
                    cache.erase( cache.begin() );
                }
                cache.push_back( std::move( context ) );
            }
            // Successful/mutating reads are never compacted and invalidate their
            // preceding refusal. Changed outcomes are never subject to an output cap.
        }
    } catch( ... ) {
        transition_stream = {};
    }
}

void record_scout_homeward_observation( transition_event event )
{
    if( !event.scout_homeward || event.reason.empty() || !transition_events_enabled() ) {
        return;
    }
    try {
        event.schema_version = 1;
        std::ostringstream subject;
        JsonOut subject_json( subject );
        subject_json.start_array();
        subject_json.write( event.site_id );
        subject_json.write( event.operation_id );
        subject_json.write( event.generation );
        subject_json.write( event.transition );
        subject_json.write( event.scout_homeward->entrypoint );
        subject_json.write( event.actor_ids );
        subject_json.end_array();
        std::ostringstream context;
        JsonOut context_json( context );
        context_json.start_array();
        context_json.write( event.outcome );
        context_json.write( event.reason );
        context_json.write( event.simulation_owner );
        context_json.write( event.handoff_epoch );
        context_json.write( event.previous_phase );
        context_json.write( event.new_phase );
        write_scout_homeward_observation( context_json, *event.scout_homeward, false );
        context_json.end_array();

        const auto retain_change = [&]( auto & subjects, transition_event & receipt, const bool commit ) {
            const auto previous = subjects.find( subject.str() );
            if( previous == subjects.end() && subjects.size() >= max_transition_events ) {
                // One extra bounded sentinel makes an exhausted subject table observable.
                const auto sentinel = subjects.find( "" );
                if( sentinel != subjects.end() && sentinel->second.truncated ) {
                    return false;
                }
                if( commit ) {
                    subjects[""].truncated = true;
                }
                receipt.outcome = "truncated";
                receipt.reason = "homeward observation subject budget exhausted; later subjects unknown";
                return true;
            }
            change_only_transition_state retained = previous == subjects.end() ?
                                                    change_only_transition_state{} :
                                                    previous->second;
            if( retained.truncated || retained.signature == context.str() ) {
                return false;
            }
            if( retained.emitted >= max_transition_events ) {
                retained.truncated = true;
                receipt.outcome = "truncated";
                receipt.reason = "homeward observation change budget exhausted; later states unknown";
                if( commit ) {
                    subjects[subject.str()] = std::move( retained );
                }
                return true;
            }
            retained.signature = context.str();
            ++retained.emitted;
            if( commit ) {
                subjects[subject.str()] = std::move( retained );
            }
            return true;
        };
        if( active_session != nullptr && active_session->result_.transition_events_collected ) {
            transition_event receipt = event;
            if( retain_change( active_session->homeward_observations_, receipt, true ) ) {
                record_transition_event( std::move( receipt ) );
            }
        }
        // The stream owns its cache, so its existing run/file reconciliation also
        // resets diagnostic deduplication after replacement, truncation or rebinding.
        if( live_transition_stream_enabled() &&
            retain_change( transition_stream.homeward_observations, event, false ) &&
            append_live_transition_event( event ) && live_transition_stream_enabled() ) {
            // Failed writes must not consume the last changed state or its budget.
            retain_change( transition_stream.homeward_observations, event, true );
        }
    } catch( ... ) {
        // A diagnostic receipt can fail without changing a native decision.
        transition_stream = {};
    }
}

void record_local_pair_handoff_snapshot( const transition_event &event,
        const std::string_view site_payload, const std::string_view owner_transition,
        const std::string_view omt )
{
    const char *const path_value = std::getenv(
                                       "OPENCLAW_HARNESS_LOCAL_PAIR_SNAPSHOT_PATH" );
    const char *const source_sha256 = std::getenv(
                                          "OPENCLAW_HARNESS_RUNTIME_SOURCE_SHA256" );
    const char *const executable_sha256 = std::getenv(
            "OPENCLAW_HARNESS_EXECUTABLE_SHA256" );
    if( path_value == nullptr || path_value[0] == '\0' || source_sha256 == nullptr ||
        source_sha256[0] == '\0' || executable_sha256 == nullptr ||
        executable_sha256[0] == '\0' || site_payload.empty() ||
        owner_transition.empty() || omt.empty() || !live_transition_stream_enabled() ||
        event.transition != "local_pair_handoff" || event.outcome != "committed" ||
        event.simulation_owner != "local" || event.run_id.empty() ||
        event.run_id != transition_stream.run_id || event.site_id.empty() ||
        event.operation_id.empty() || event.generation <= 0 || event.handoff_epoch <= 0 ||
        event.game_minutes < 0 || event.actor_ids.size() != 2 ) {
        return;
    }

    const std::filesystem::path path( path_value );
    std::error_code error;
    if( std::filesystem::exists( path, error ) || error ) {
        return;
    }
    const std::filesystem::path temporary = path.string() + ".tmp." + event.run_id;
    std::ofstream output( temporary, std::ios::binary | std::ios::trunc );
    if( !output ) {
        return;
    }
    JsonOut json( output );
    json.start_object();
    json.member( "schema_version", 1 );
    json.member( "run_id", event.run_id );
    json.member( "source" );
    json.start_object();
    json.member( "runtime_source_sha256", source_sha256 );
    json.member( "executable_sha256", executable_sha256 );
    json.end_object();
    json.member( "transition" );
    json.start_object();
    json.member( "domain", event.domain );
    json.member( "transition", event.transition );
    json.member( "outcome", event.outcome );
    json.member( "site_id", event.site_id );
    json.member( "operation_id", event.operation_id );
    json.member( "actor_ids", event.actor_ids );
    json.member( "generation", event.generation );
    json.member( "simulation_owner", event.simulation_owner );
    json.member( "previous_state", event.previous_phase );
    json.member( "new_state", event.new_phase );
    json.member( "handoff_epoch", event.handoff_epoch );
    json.member( "game_minutes", event.game_minutes );
    json.member( "omt", omt );
    json.member( "owner_transition", owner_transition );
    json.end_object();
    json.member( "site_payload" );
    *json.get_stream() << site_payload;
    json.set_need_separator();
    json.end_object();
    output << '\n';
    output.close();
    if( !output ) {
        std::filesystem::remove( temporary, error );
        return;
    }
    std::filesystem::rename( temporary, path, error );
    if( error ) {
        std::filesystem::remove( temporary, error );
    }
}

void record_fixture_monster_lifecycle( const monster &critter, const std::string_view event,
                                       const std::string_view owner )
{
    const char *const selected_actor = std::getenv(
                                           "OPENCLAW_HARNESS_R019_LIFECYCLE_ACTOR_ID" );
    const char *const selected_run = std::getenv( "OPENCLAW_HARNESS_R019_LIFECYCLE_RUN_ID" );
    const char *const active_run = std::getenv( "OPENCLAW_HARNESS_RUN_ID" );
    if( selected_actor == nullptr || selected_actor[0] == '\0' || selected_run == nullptr ||
        active_run == nullptr || std::string_view( selected_run ) != active_run ||
        critter.get_value( "caol_fixture_actor_id" ).str() != selected_actor ) {
        return;
    }
    map &here = get_map();
    transition_event record;
    record.domain = "r019_fixture_lifecycle";
    record.transition = std::string( event );
    record.outcome = "diagnostic";
    record.reason = "exact_fixture_actor";
    record.simulation_owner = std::string( owner );
    record.turn = to_turns<int>( calendar::turn - calendar::turn_zero );
    record.game_minutes = to_minutes<int>( calendar::turn - calendar::start_of_cataclysm );
    record.fixture_actor_id = selected_actor;
    record.lifecycle_event = std::string( event );
    record.monster_type = critter.type->id.str();
    record.absolute_position = critter.pos_abs().to_string_writable();
    record.relative_position = critter.pos_bub( here ).to_string_writable();
    record.hitpoints = critter.get_hp();
    record.dead = critter.is_dead();
    record.visible = get_avatar().sees( here, critter );
    record_live_transition_event( std::move( record ) );
}

void record_certification_save_receipt( const int game_minutes, const std::string &world_path )
{
    const auto required_environment = []( const char *const name ) -> std::string {
        const char *const value = std::getenv( name );
        return value != nullptr ? value : "";
    };
    transition_event event;
    event.domain = "certification";
    event.transition = "save_receipt";
    event.outcome = "committed";
    event.reason = "game_save_completed";
    event.game_minutes = game_minutes;
    event.certification_round_id = required_environment( "OPENCLAW_CERTIFICATION_ROUND_ID" );
    event.certification_lease_id = required_environment( "OPENCLAW_CERTIFICATION_LEASE_ID" );
    const std::string capability = required_environment(
                                       "OPENCLAW_CERTIFICATION_SAVE_CAPABILITY" );
    event.certification_previous_world_tree_sha256 = required_environment(
                "OPENCLAW_CERTIFICATION_PREVIOUS_WORLD_TREE_SHA256" );
    event.certification_previous_world_save_sha256 = required_environment(
                "OPENCLAW_CERTIFICATION_PREVIOUS_WORLD_SAVE_SHA256" );
    const std::string sequence = required_environment( "OPENCLAW_CERTIFICATION_SAVE_SEQUENCE" );
    const auto parsed = std::from_chars( sequence.data(), sequence.data() + sequence.size(),
                                         event.certification_save_sequence );
    if( event.certification_round_id.empty() || event.certification_lease_id.empty() ||
        capability.empty() ||
        event.certification_previous_world_tree_sha256.size() != 64 ||
        event.certification_previous_world_save_sha256.size() != 64 ||
        parsed.ec != std::errc() || parsed.ptr != sequence.data() + sequence.size() ||
        event.certification_save_sequence == 0 ) {
        return;
    }
    event.certification_current_world_tree_sha256 = world_tree_sha256( world_path );
    event.certification_current_world_save_sha256 = event.certification_current_world_tree_sha256;
    if( event.certification_current_world_tree_sha256.size() != 64 ) {
        return;
    }
    event.certification_process_pid = current_process_pid();
    event.certification_proof = hmac_sha256( capability, certification_receipt_facts( event ) );
    record_live_transition_event( std::move( event ) );
}

std::string_view to_string( const section target )
{
    static constexpr std::array<std::string_view, section_count> names = {
        "world_serialize",
        "world_deserialize",
        "structural_maintenance",
        "structural_outings",
        "structural_scan",
        "structural_dispatch",
        "live_dispatch_plan",
        "live_dispatch_apply",
        "live_return_apply",
        "loaded_covert_prepass",
        "loaded_covert_member_motor",
        "loaded_covert_overmap_route_solve",
        "loaded_covert_local_path_solve",
        "hostile_search_route_solve",
        "hostile_search_fire_comparison",
        "hostile_search_relaxed_diagnostic",
    };
    return names[enum_index( target )];
}

std::string_view to_string( const counter target )
{
    static constexpr std::array<std::string_view, counter_count> names = {
        "world_serialize_calls",
        "world_deserialize_calls",
        "structural_maintenance_updates",
        "structural_scan_sites_considered",
        "structural_scan_candidates_sampled",
        "structural_scan_sites_skipped_not_camp",
        "structural_outing_sites_considered",
        "structural_dispatch_sites_considered",
        "live_dispatch_plans",
        "live_dispatch_applies",
        "live_return_applies",
        "loaded_covert_prepass_calls",
        "loaded_covert_members_processed",
        "loaded_covert_overmap_route_solves",
        "loaded_covert_local_path_solves",
        "transition_stream_bytes_read",
        "transition_stream_records_validated",
        "hostile_search_route_solves",
        "hostile_search_fire_comparisons",
        "hostile_search_relaxed_diagnostics",
    };
    return names[enum_index( target )];
}

std::string_view to_string( const site_service target )
{
    static constexpr std::array<std::string_view, site_service_count> names = {
        "scan_considered",
        "scan_samples",
        "outing_considered",
        "dispatch_considered",
        "live_dispatch_plan",
        "live_return_apply",
    };
    return names[enum_index( target )];
}
} // namespace bandit_live_world_probe
