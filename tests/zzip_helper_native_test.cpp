#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#if defined( ZZIP_HELPER_NATIVE_STANDALONE )
#define CATCH_CONFIG_MAIN
#endif
#include "cata_catch.h"
#include "std_hash_fs_path.h"
#include "zzip.h"
#include <flatbuffers/flexbuffers.h>
#include <zstd/common/mem.h>
#include <zstd/common/xxhash.h>

namespace
{
class temp_world
{
    public:
        temp_world() {
            path = std::filesystem::temp_directory_path() /
                   ( "caol_zzip_helper_native_" + std::to_string(
                         std::chrono::steady_clock::now().time_since_epoch().count() ) );
            std::filesystem::create_directories( path / "maps/x.y.z" );
            std::ofstream( path / "worldoptions.json" ) << "{}\n";
            std::ofstream( path / "maps.dict", std::ios::binary );
        }
        ~temp_world() {
            std::error_code ec;
            std::filesystem::remove_all( path, ec );
        }
        std::filesystem::path path;
};

void write_text( const std::filesystem::path &path, std::string_view text )
{
    std::ofstream output( path, std::ios::binary );
    output.write( text.data(), static_cast<std::streamsize>( text.size() ) );
}

std::string_view view( const std::vector<std::byte> &bytes )
{
    return { reinterpret_cast<const char *>( bytes.data() ), bytes.size() };
}

std::string shell_quote( const std::string &value )
{
#if defined( _WIN32 )
    return "\"" + value + "\"";
#else
    std::string quoted = "'";
    for( char c : value ) {
        if( c == '\'' ) {
            quoted += "'\\''";
        } else {
            quoted += c;
        }
    }
    quoted += '\'';
    return quoted;
#endif
}

std::string helper_command_prefix()
{
#if defined( _WIN32 )
    return ".\\zzip.exe";
#else
    return "./zzip";
#endif
}

int compress( const std::filesystem::path &path )
{
    const std::string command = helper_command_prefix() + " " + shell_quote( path.string() );
    return std::system( command.c_str() );
}
} // namespace

TEST_CASE( "zzip_helper_emits_native_checked_footer", "[.][zzip]" )
{
    temp_world world;
    const auto maps = world.path / "maps/x.y.z";
    const auto archive_path = world.path / "maps/x.y.z.zzip";
    const auto first = maps / "a.b.c.map";
    const auto second = maps / "d.e.f.map";
    const auto third = maps / "g.h.i.map";

    write_text( first, "first map" );
    REQUIRE( compress( first ) == 0 );
    write_text( second, "second map" );
    REQUIRE( compress( second ) == 0 );

    {
        auto native = zzip::load( archive_path );
        REQUIRE( native.has_value() );
        REQUIRE( native->delete_files( { "a.b.c.map" } ) );
    }
    {
        auto deleted_reader = zzip::checked_reader::open( archive_path );
        REQUIRE( deleted_reader.has_value() );
        CHECK_FALSE( deleted_reader->has_file( "a.b.c.map" ) );
    }

    write_text( third, "third map" );
    REQUIRE( compress( third ) == 0 );

    auto reader = zzip::checked_reader::open( archive_path );
    REQUIRE( reader.has_value() );
    const auto second_data = reader->get_file( "d.e.f.map" );
    REQUIRE( second_data.has_value() );
    CHECK( view( *second_data ) == "second map" );
    const auto third_data = reader->get_file( "g.h.i.map" );
    REQUIRE( third_data.has_value() );
    CHECK( view( *third_data ) == "third map" );
    CHECK_FALSE( reader->has_file( "a.b.c.map" ) );
    CHECK_FALSE( reader->get_file( "a.b.c.map" ).has_value() );
}

TEST_CASE( "zzip_helper_does_not_replace_malformed_existing_archive", "[.][zzip]" )
{
    temp_world world;
    const auto archive_path = world.path / "maps/x.y.z.zzip";
    const auto input = world.path / "maps/x.y.z/a.b.c.map";
    write_text( archive_path, "malformed archive" );
    write_text( input, "should not be packed" );

    CHECK( compress( input ) != 0 );
    std::ifstream archive( archive_path, std::ios::binary );
    const std::string contents{ std::istreambuf_iterator<char>( archive ), {} };
    CHECK( contents == "malformed archive" );
}

TEST_CASE( "zzip_helper_refuses_incomplete_scan_without_losing_checked_entry", "[.][zzip]" )
{
    temp_world world;
    const auto maps = world.path / "maps/x.y.z";
    const auto archive_path = world.path / "maps/x.y.z.zzip";
    const auto first = maps / "a.b.c.map";
    const auto second = maps / "d.e.f.map";
    const auto third = maps / "g.h.i.map";
    write_text( first, "first map" );
    REQUIRE( compress( first ) == 0 );
    write_text( second, "second map" );
    REQUIRE( compress( second ) == 0 );
    {
        std::fstream archive( archive_path, std::ios::in | std::ios::out | std::ios::binary );
        REQUIRE( archive.good() );
        archive.seekp( 24 ); // Damage only the first entry's frame magic, not the footer.
        archive.put( '\0' );
    }
    std::ifstream before_stream( archive_path, std::ios::binary );
    const std::string before{ std::istreambuf_iterator<char>( before_stream ), {} };
    {
        auto reader = zzip::checked_reader::open( archive_path );
        REQUIRE( reader.has_value() );
        const auto second_data = reader->get_file( "d.e.f.map" );
        REQUIRE( second_data.has_value() );
        CHECK( view( *second_data ) == "second map" );
    }
    write_text( third, "third map" );
    CHECK( compress( third ) != 0 );
    std::ifstream after_stream( archive_path, std::ios::binary );
    const std::string after{ std::istreambuf_iterator<char>( after_stream ), {} };
    CHECK( after == before );
    auto reader = zzip::checked_reader::open( archive_path );
    REQUIRE( reader.has_value() );
    const auto second_data = reader->get_file( "d.e.f.map" );
    REQUIRE( second_data.has_value() );
    CHECK( view( *second_data ) == "second map" );
}

TEST_CASE( "zzip_helper_preserves_checksum_first_metadata", "[.][zzip]" )
{
    temp_world world;
    const auto maps = world.path / "maps/x.y.z";
    const auto archive_path = world.path / "maps/x.y.z.zzip";
    const auto first = maps / "a.b.c.map";
    const auto second = maps / "d.e.f.map";
    write_text( first, "first map" );
    REQUIRE( compress( first ) == 0 );
    std::ifstream input( archive_path, std::ios::binary );
    std::string bytes{ std::istreambuf_iterator<char>( input ), {} };
    const size_t filename_frame = 8 + std::string( "a.b.c.map" ).size();
    constexpr size_t header_size = 24;
    constexpr size_t checksum_frame = 16;
    REQUIRE( bytes.size() > header_size + filename_frame + checksum_frame );
    const auto name = bytes.substr( header_size, filename_frame );
    const auto checksum = bytes.substr( header_size + filename_frame, checksum_frame );
    bytes.replace( header_size, filename_frame + checksum_frame, checksum + name );
    write_text( archive_path, bytes );
    {
        auto reader = zzip::checked_reader::open( archive_path );
        REQUIRE( reader.has_value() );
        const auto first_data = reader->get_file( "a.b.c.map" );
        REQUIRE( first_data.has_value() );
        CHECK( view( *first_data ) == "first map" );
    }
    write_text( second, "second map" );
    REQUIRE( compress( second ) == 0 );
    auto reader = zzip::checked_reader::open( archive_path );
    REQUIRE( reader.has_value() );
    const auto first_data = reader->get_file( "a.b.c.map" );
    REQUIRE( first_data.has_value() );
    CHECK( view( *first_data ) == "first map" );
}

TEST_CASE( "zzip_helper_preserves_leading_extension_frame", "[.][zzip]" )
{
    temp_world world;
    const auto maps = world.path / "maps/x.y.z";
    const auto archive_path = world.path / "maps/x.y.z.zzip";
    const auto first = maps / "a.b.c.map";
    const auto second = maps / "d.e.f.map";
    write_text( first, "first map" );
    REQUIRE( compress( first ) == 0 );
    std::ifstream input( archive_path, std::ios::binary );
    std::string bytes{ std::istreambuf_iterator<char>( input ), {} };
    constexpr size_t header_size = 24;
    const size_t old_footer = MEM_readLE64( bytes.data() + 8 );
    REQUIRE( old_footer < bytes.size() - header_size );
    const size_t old_content_end = bytes.size() - old_footer;
    const std::string extension{ "\x52\x2a\x4d\x18\x00\x00\x00\x00", 8 };
    bytes.erase( old_content_end );
    bytes.insert( header_size, extension );
    const size_t end = old_content_end + extension.size();
    flexbuffers::Builder builder;
    const auto root = builder.StartMap();
    const auto entries = builder.StartMap( "entries" );
    const auto entry = builder.StartMap( "a.b.c.map" );
    builder.UInt( "offset", header_size );
    builder.UInt( "len", end - header_size );
    builder.EndMap( entry );
    builder.EndMap( entries );
    const auto meta = builder.StartMap( "meta" );
    builder.UInt( "content_end", end );
    builder.UInt( "total_content_size", end - header_size );
    builder.EndMap( meta );
    builder.EndMap( root );
    builder.Finish();
    const auto &footer = builder.GetBuffer();
    bytes.append( reinterpret_cast<const char *>( footer.data() ), footer.size() );
    MEM_writeLE64( bytes.data() + 8, footer.size() );
    MEM_writeLE64( bytes.data() + 16, XXH64( footer.data(), footer.size(), 0x1337C0DE ) );
    write_text( archive_path, bytes );
    auto before = zzip::checked_reader::open( archive_path );
    REQUIRE( before.has_value() );
    REQUIRE( before->get_file( "a.b.c.map" ).has_value() );
    before.reset();
    write_text( second, "second map" );
    REQUIRE( compress( second ) == 0 );
    auto after = zzip::checked_reader::open( archive_path );
    REQUIRE( after.has_value() );
    const auto first_data = after->get_file( "a.b.c.map" );
    REQUIRE( first_data.has_value() );
    CHECK( view( *first_data ) == "first map" );
    const auto second_data = after->get_file( "d.e.f.map" );
    REQUIRE( second_data.has_value() );
    CHECK( view( *second_data ) == "second map" );
}

#if !defined( _WIN32 )
TEST_CASE( "safe_zzip_helper_rejects_input_symlink_inside_world", "[.][zzip]" )
{
    temp_world world;
    const auto real_overmaps = world.path / "real_overmaps";
    std::filesystem::create_directories( world.path / "overmaps" );
    std::ofstream( world.path / "overmaps.dict", std::ios::binary );
    const auto plain = world.path / "o.0.0";
    write_text( plain, "valid overmap" );
    REQUIRE( compress( plain ) == 0 );
    std::filesystem::remove( plain );
    const std::string control = "./zzip --safe-overmap-v3 " +
                                shell_quote( ( world.path / "overmaps/o.0.0.zzip" ).string() );
    REQUIRE( std::system( control.c_str() ) == 0 );
    std::filesystem::remove( plain );
    std::filesystem::rename( world.path / "overmaps", real_overmaps );
    std::filesystem::create_directory_symlink( real_overmaps, world.path / "overmaps" );

    const std::string command = helper_command_prefix() + " --safe-overmap-v3 " +
                                shell_quote( ( world.path / "overmaps/o.0.0.zzip" ).string() );
    CHECK( std::system( command.c_str() ) != 0 );
}
#endif
