#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iostream>
#include <optional>
#include <map>
#include <regex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <zstd/zstd.h>
#include <zstd/common/mem.h>
#include <zstd/common/xxhash.h>
#include <flatbuffers/flexbuffers.h>

// This is a c++ utility written like a oneshot python script.
// Do not consider code here to exemplify best practices.

std::string_view kZzipExt{ ".zzip" };
std::string_view kMapMemoryExt{ ".mm1" };
std::string_view kSavExt{ ".sav" };

std::string_view kMapsFolder{ "maps" };
std::string_view kOvermapsFolder{ "overmaps" };

std::string_view kMapsDict{ "maps.dict" };
std::string_view kOvermapsDict{ "overmaps.dict" };
std::string_view kMapMemoryDict{ "mmr.dict" };

constexpr unsigned int kEntryFileNameMagic = 0;
constexpr unsigned int kEntryChecksumMagic = 1;
constexpr unsigned int kFooterChecksumMagic = 15;

constexpr uint64_t kCheckumSeed = 0x1337C0DE;
constexpr uint64_t kDeletedChecksumTombstone = 0xDE1337ED;

constexpr std::string_view kEntriesKey{ "entries" };
constexpr std::string_view kEntryOffsetKey{ "offset" };
constexpr std::string_view kEntryLenKey{ "len" };
constexpr std::string_view kMetaKey{ "meta" };
constexpr std::string_view kMetaContentEndKey{ "content_end" };
constexpr std::string_view kMetaTotalContentSizeKey{ "total_content_size" };

// Match the native checked reader's bounded footer-shape validation before
// consulting an untrusted flexbuffer index.
static bool checked_footer_value( const uint8_t *data, size_t size, size_t at,
                                  uint8_t parent_width, uint8_t packed_type, unsigned depth,
                                  size_t &remaining, size_t &key_budget )
{
    const auto valid_width = []( uint64_t width ) {
        return width == 1 || width == 2 || width == 4 || width == 8;
    };
    if( !valid_width( parent_width ) || at > size || parent_width > size - at || remaining == 0 ) {
        return false;
    }
    --remaining;
    const auto type = static_cast<flexbuffers::Type>( packed_type >> 2 );
    if( type == flexbuffers::FBT_UINT || type == flexbuffers::FBT_INT ) {
        return true;
    }
    if( type != flexbuffers::FBT_MAP || depth == 0 ) {
        return false;
    }
    const size_t width = 1U << ( packed_type & 3 );
    const uint64_t offset = flexbuffers::ReadUInt64( data + at, parent_width );
    if( offset > at ) {
        return false;
    }
    const size_t values = at - offset;
    if( values < 3 * width ) {
        return false;
    }
    const uint64_t count = flexbuffers::ReadUInt64( data + values - width, width );
    if( count > ( size - values ) / ( width + 1 ) ) {
        return false;
    }
    const size_t keys_offset = values - 3 * width;
    const uint64_t keys_back = flexbuffers::ReadUInt64( data + keys_offset, width );
    const uint64_t keys_width = flexbuffers::ReadUInt64( data + keys_offset + width, width );
    if( !valid_width( keys_width ) || keys_back > keys_offset ) {
        return false;
    }
    const size_t keys = keys_offset - keys_back;
    if( keys < keys_width || count > ( size - keys ) / keys_width ||
        flexbuffers::ReadUInt64( data + keys - keys_width, keys_width ) != count ) {
        return false;
    }
    const char *previous = nullptr;
    for( size_t i = 0; i < count; ++i ) {
        const size_t key_at = keys + i * keys_width;
        const uint64_t key_back = flexbuffers::ReadUInt64( data + key_at, keys_width );
        if( key_back == 0 || key_back > key_at ) {
            return false;
        }
        const char *key = reinterpret_cast<const char *>( data + key_at - key_back );
        const auto *terminator = static_cast<const char *>( std::memchr( key, 0,
                                 std::min( key_budget, size - ( key_at - static_cast<size_t>( key_back ) ) ) ) );
        if( !terminator || ( previous && std::strcmp( previous, key ) >= 0 ) ) {
            return false;
        }
        key_budget -= static_cast<size_t>( terminator - key ) + 1;
        if( !checked_footer_value( data, size, values + i * width, width,
                                   data[values + count * width + i], depth - 1, remaining, key_budget ) ) {
            return false;
        }
        previous = key;
    }
    return true;
}

struct checked_index {
    size_t content_end;
    std::map<std::string, std::pair<size_t, size_t>> entries;
};

static std::optional<checked_index> checked_archive_index( const std::vector<char> &bytes )
{
    constexpr size_t header_size = ZSTD_SKIPPABLEHEADERSIZE + 2 * sizeof( uint64_t );
    if( bytes.size() < header_size + 3 ) {
        return std::nullopt;
    }
    const uint64_t footer_size = MEM_readLE64( bytes.data() + ZSTD_SKIPPABLEHEADERSIZE );
    const uint64_t checksum = MEM_readLE64( bytes.data() + ZSTD_SKIPPABLEHEADERSIZE + sizeof( uint64_t ) );
    if( footer_size < 3 || footer_size > bytes.size() - header_size ) {
        return std::nullopt;
    }
    const auto *footer = reinterpret_cast<const uint8_t *>( bytes.data() + bytes.size() - footer_size );
    if( XXH64( footer, footer_size, kCheckumSeed ) != checksum ) {
        return std::nullopt;
    }
    const uint8_t width = footer[footer_size - 1];
    if( ( width != 1 && width != 2 && width != 4 && width != 8 ) ||
        width > footer_size - 2 || footer[footer_size - 2] >> 2 != flexbuffers::FBT_MAP ) {
        return std::nullopt;
    }
    size_t remaining = footer_size;
    size_t key_budget = footer_size;
    if( !checked_footer_value( footer, footer_size, footer_size - 2 - width,
                               width, footer[footer_size - 2], 3, remaining, key_budget ) ) {
        return std::nullopt;
    }
    const auto root = flexbuffers::GetRoot( footer, footer_size );
    const auto meta = root.AsMap()[kMetaKey.data()];
    if( !meta.IsMap() ) {
        return std::nullopt;
    }
    const auto end = meta.AsMap()[kMetaContentEndKey.data()];
    if( !end.IsIntOrUint() || ( end.IsInt() && end.AsInt64() < 0 ) ||
        end.AsUInt64() < header_size || end.AsUInt64() > bytes.size() - footer_size ) {
        return std::nullopt;
    }
    checked_index result{ static_cast<size_t>( end.AsUInt64() ), {} };
    const auto indexed = root.AsMap()[kEntriesKey.data()];
    if( !indexed.IsMap() ) {
        return std::nullopt;
    }
    const auto map = indexed.AsMap();
    const auto keys = map.Keys();
    const auto values = map.Values();
    for( size_t i = 0; i < values.size(); ++i ) {
        const auto entry = values[i];
        if( !entry.IsMap() ) {
            return std::nullopt;
        }
        const auto offset = entry.AsMap()[kEntryOffsetKey.data()];
        const auto length = entry.AsMap()[kEntryLenKey.data()];
        if( !offset.IsIntOrUint() || !length.IsIntOrUint() ||
            ( offset.IsInt() && offset.AsInt64() < 0 ) ||
            ( length.IsInt() && length.AsInt64() < 0 ) ||
            offset.AsUInt64() < header_size || offset.AsUInt64() > result.content_end ||
            length.AsUInt64() > result.content_end - offset.AsUInt64() ) {
            return std::nullopt;
        }
        result.entries.emplace( keys[i].AsKey(),
                                std::make_pair( static_cast<size_t>( offset.AsUInt64() ),
                                                static_cast<size_t>( length.AsUInt64() ) ) );
    }
    return result;
}

struct IDK : public std::runtime_error {
    IDK( std::filesystem::path file ) : runtime_error{ "Don't know what to do with " + file.generic_u8string() } {}
};

struct ZstdError : public std::exception {
    ZstdError( const std::filesystem::path &context, size_t offset, size_t code,
               std::string message ) : offset{ offset }, code { code } {
        what_str = context.generic_u8string() + std::to_string( offset ) + ":" + ": " + message;
        if( ZSTD_isError( code ) ) {
            what_str = std::move( what_str ) + "\nZSTD error: " + ZSTD_getErrorString( ZSTD_getErrorCode(
                           code ) );
        }
    }

    virtual const char *what() const noexcept override {
        return what_str.c_str();
    }

    size_t offset;
    size_t code;
    std::string what_str;
};

struct FsError : public std::exception {
    FsError( const std::filesystem::path &context, std::error_code ec, std::string message ) : ec{ ec } {
        what_str = context.generic_u8string() + ": " + message;
        if( ec ) {
            what_str = std::move( what_str ) + "\nFS error: " + ec.message();
        }
    }

    virtual const char *what() const noexcept override {
        return what_str.c_str();
    }

    std::error_code ec;
    std::string what_str;
};

struct ZzipError : public std::exception {
    ZzipError( const std::filesystem::path &context, size_t offset, std::string message ) : offset{offset} {
        what_str = context.generic_u8string() + ":" + std::to_string( offset ) + ": " + message;
    }

    virtual const char *what() const noexcept override {
        return what_str.c_str();
    }

    size_t offset;
    std::string what_str;
};

static std::pair<std::filesystem::path, std::filesystem::path>
get_world_root_and_relative_content_path(
    std::filesystem::path const &content )
{
    std::filesystem::path absolute_content = content;
    std::error_code ec;
    if( !absolute_content.is_absolute() ) {
        absolute_content = std::filesystem::canonical( absolute_content, ec );
        if( ec ) {
            throw FsError( content, ec, "Unable to absolutize path." );
        }
    }

    std::filesystem::path world_root = absolute_content;

    // Walk the path looking for worldoptions.json.
    while( world_root.has_relative_path() &&
           !std::filesystem::exists( world_root / "worldoptions.json", ec ) && !ec ) {
        world_root = world_root.parent_path();
    }
    if( ec || !world_root.has_relative_path() ) {
        throw FsError( content, ec, "Unable to find worldoptions.json, cannot find world root folder." );
    }
    return std::pair{ world_root, absolute_content.lexically_relative( world_root ) };
}

static void reject_symlink_components( const std::filesystem::path &input )
{
    for( const auto &part : input ) {
        if( part == ".." ) {
            throw FsError( input, {}, "Parent traversal is not allowed in safe mode." );
        }
    }
    std::error_code ec;
    const std::filesystem::path absolute = ( input.is_absolute() ? input :
            std::filesystem::current_path( ec ) / input ).lexically_normal();
    if( ec ) {
        throw FsError( input, ec, "Unable to resolve input path." );
    }
    std::filesystem::path world_root = absolute;
    while( world_root.has_relative_path() &&
           !std::filesystem::exists( world_root / "worldoptions.json", ec ) && !ec ) {
        world_root = world_root.parent_path();
    }
    if( ec || !world_root.has_relative_path() ) {
        throw FsError( input, ec, "Unable to find world root for input path." );
    }

    std::filesystem::path current = world_root;
    std::vector<std::filesystem::path> components{ current };
    for( const std::filesystem::path &component : absolute.lexically_relative( world_root ) ) {
        current /= component;
        components.emplace_back( current );
    }
    for( const std::filesystem::path &candidate : components ) {
        const auto status = std::filesystem::symlink_status( candidate, ec );
        if( ec ) {
            throw FsError( candidate, ec, "Unable to inspect input path component." );
        }
        if( std::filesystem::is_symlink( status ) ) {
            throw FsError( candidate, {}, "Symbolic-link input paths are not allowed." );
        }
    }
}

struct Exn {
    virtual ~Exn() = default;
    [[noreturn]] virtual void throw_exception() = 0;
};

template<typename E>
struct ExnHolder : Exn {
    template<typename T = E>
    ExnHolder( T && e ) : e{std::forward<T>( e )} {}
    virtual ~ExnHolder() override = default;
    [[noreturn]] virtual void throw_exception() override {
        throw std::move( e );
    }

    E e;
};

struct ExnPtr {
    ExnPtr() = default;
    ExnPtr( ExnPtr && ) = default;

    template<typename E>
    ExnPtr( E &&e ) : ep{std::make_unique<ExnHolder<std::decay_t<E>>>( std::forward<E>( e ) )} {}

    ExnPtr &operator=( ExnPtr &&e ) = default;

    template<typename E>
    ExnPtr &operator=( E &&e ) {
        ep = std::make_unique<ExnHolder<std::decay_t<E>>>( std::forward<E>( e ) );
        return *this;
    }

    operator bool() const {
        return static_cast<bool>( ep );
    }

    [[noreturn]] void throw_exception() {
        ep->throw_exception();
        // Some compiler's can't figure out the [[noreturn]] on Exn::throw_exception()
#if defined(__GNUC__) || defined(__clang__)
        __builtin_unreachable();
#elif defined(_MSC_VER)
        __assume( false );
#else
#error Unexpected compiler.
#endif
    }

    std::unique_ptr<Exn> ep;
};

struct ZzipEntry {
    std::string path;
    uint64_t checksum;
    const char *base;
    size_t size;
    size_t offset;
    size_t encoded_size;
};

struct ZzipStream {
    private:
        std::filesystem::path zzip_path;
        const std::vector<char> &zzip_contents;
        const char *base;
        ExnPtr err;
    public:

        ZzipStream( std::filesystem::path zzip_path, const std::vector<char> &zzip_contents ) : zzip_path{ zzip_path },
            zzip_contents{ zzip_contents }, base{ zzip_contents.data() } {
            size_t remaining_len = zzip_contents.size();

            // Skip the zzip header.
            if( remaining_len < ZSTD_SKIPPABLEHEADERSIZE + 2 * sizeof( uint64_t ) ||
                !ZSTD_isSkippableFrame( base, remaining_len ) ) {
                err = ZzipError( zzip_path, 0, "Zzip does not start with skippable frame." );
                return;
            }

            // The first frame of a zzip should be a skippable frame of two 64 bit ints
            ZSTD_FrameHeader header;
            size_t error_code = ZSTD_getFrameHeader( &header, base, remaining_len );
            if( error_code != 0 ||
                header.dictID != kFooterChecksumMagic ||
                header.frameContentSize != 2 * sizeof( uint64_t ) ) {
                err = ZzipError( zzip_path, 0, "Error reading zzip header." );
                return;
            }

            base += ZSTD_SKIPPABLEHEADERSIZE + 2 * sizeof( uint64_t );
        }

        bool good() {
            return !err;
        }

        ExnPtr &e() {
            return err;
        }

        std::optional<ZzipEntry> next_entry() {
            std::optional<ZzipEntry> entry;
            if( err ) {
                return entry;
            }

            size_t remaining_len = zzip_contents.size() - ( base - zzip_contents.data() );

#define RETURN_ERROR(e) err = e; return entry

            ZSTD_FrameHeader header;
            size_t error_code = 0;

            std::string filename;
            uint64_t checksum = 0;
            size_t entry_offset = zzip_contents.size() - remaining_len;

            while( remaining_len > 0 && ZSTD_isFrame( base, remaining_len ) ) {
                size_t offset = zzip_contents.size() - remaining_len;
                size_t frame_size = ZSTD_findFrameCompressedSize( base, remaining_len );
                if( ZSTD_isError( frame_size ) ) {
                    RETURN_ERROR( ZstdError( zzip_path, offset, frame_size, "Error reading frame size." ) );
                }
                if( frame_size > remaining_len ) {
                    RETURN_ERROR( ZzipError( zzip_path, offset, "Frame size exceeds remaining file" ) );
                }
                if( ZSTD_isSkippableFrame( base, remaining_len ) ) {
                    error_code = ZSTD_getFrameHeader( &header, base, remaining_len );
                    if( error_code ) {
                        RETURN_ERROR( ZstdError( zzip_path, offset, error_code, "Error reading frame header." ) );
                    }
                    if( header.dictID == kEntryFileNameMagic ) {
                        filename.resize( header.frameContentSize );
                        error_code = ZSTD_readSkippableFrame( filename.data(), filename.size(), nullptr, base,
                                                              remaining_len );
                        if( ZSTD_isError( error_code ) || error_code != header.frameContentSize ) {
                            RETURN_ERROR( ZstdError( zzip_path, offset, error_code, "Error reading filename header." ) );
                        }
                    }
                    if( header.dictID == kEntryChecksumMagic ) {
                        uint64_t raw_checksum;
                        error_code = ZSTD_readSkippableFrame( &raw_checksum, sizeof( checksum ), nullptr, base,
                                                              remaining_len );
                        if( ZSTD_isError( error_code ) || error_code != sizeof( uint64_t ) ) {
                            RETURN_ERROR( ZstdError( zzip_path, offset, error_code, "Error reading checksum." ) );
                        }
                        checksum = MEM_readLE64( &raw_checksum );
                    }
                    base += frame_size;
                    remaining_len -= frame_size;
                    continue;
                }

                // At this point we should have read the filename and compressed frame checksums.
                // If either is missing, the end of the zzip is corrupt.
                if( filename.empty() || checksum == 0 ) {
                    RETURN_ERROR( ZzipError( zzip_path, offset, "Entry metadata missing." ) );
                }

                if( frame_size > remaining_len ) {
                    RETURN_ERROR( ZzipError( zzip_path, offset, filename + ": compressed contents truncated." ) );
                }

                uint64_t computed_checksum = XXH64( base, frame_size, kCheckumSeed );
                if( checksum != computed_checksum && !( checksum == kDeletedChecksumTombstone &&
                                                        ZSTD_findDecompressedSize( base, frame_size ) == 0 ) ) {
                    RETURN_ERROR( ZzipError( zzip_path, offset, filename + ": compressed frame corrupted." ) );
                }

                entry.emplace();
                entry->base = base;
                entry->checksum = checksum;
                entry->path = std::move( filename );
                entry->size = frame_size;
                entry->offset = entry_offset;
                entry->encoded_size = static_cast<size_t>( base + frame_size -
                                      ( zzip_contents.data() + entry_offset ) );

                base += frame_size;

                return entry;
            }
            if( !filename.empty() || checksum != 0 ) {
                RETURN_ERROR( ZzipError( zzip_path, zzip_contents.size() - remaining_len,
                                         "Expected a compressed frame after entry metadata." ) );
            }
            return entry;
#undef RETURN_ERROR
        }
};

static int decompress_to( std::filesystem::path const &zzip_path,
                          std::filesystem::path output_folder,
                          std::filesystem::path const &dict,
                          const std::optional<std::string> &expected_overmap = std::nullopt,
                          bool exclusive_output = false )
{
    std::cout << "Decompressing " << zzip_path.generic_u8string() << " -> " <<
              output_folder.generic_u8string() << std::endl;
    std::string zzip_path_string = zzip_path.generic_u8string();

    std::error_code ec;
    if( !std::filesystem::is_directory( output_folder ) &&
        ( !std::filesystem::create_directories( output_folder, ec ) || ec ) ) {
        throw FsError( output_folder, ec, "Unable to create output folder." );
    }

    if( !std::filesystem::is_regular_file( zzip_path, ec ) || ec ) {
        throw FsError( zzip_path, ec, "Not a file." );
    }
    std::ifstream zip{ zzip_path, std::ios::binary };
    if( !zip ) {
        throw std::runtime_error( zzip_path_string + ": Unable to open file." );
    }

    zip.seekg( 0, std::ios_base::end );
    std::streamoff zzip_size = zip.tellg();
    zip.seekg( 0 );
    std::vector<char> zzip_contents;
    zzip_contents.resize( zzip_size );
    zip.read( zzip_contents.data(), zzip_size );

    ZSTD_DCtx *ctx = ZSTD_createDCtx();

    std::vector<char> dictionary;
    if( !dict.empty() ) {
        std::ifstream d{ dict, std::ios::binary };
        if( d ) {
            d.seekg( 0, std::ios_base::end );
            std::streamoff dict_size = d.tellg();
            d.seekg( 0 );

            dictionary.resize( dict_size );
            d.read( dictionary.data(), dict_size );
            ZSTD_DCtx_loadDictionary_byReference( ctx, dictionary.data(), dictionary.size() );
        } else {
            throw std::runtime_error( dict.generic_u8string() + ": Cannot open dictionary." );
        }
    }

    // Iterate through the zstd frames indexing each file as we get to it.

    std::map<std::string, ZzipEntry> entry_map;

    ZzipStream zs( zzip_path, zzip_contents );
    while( std::optional<ZzipEntry> entry = zs.next_entry() ) {
        const std::string &filename = entry->path;
        size_t checksum = entry->checksum;

        if( checksum == kDeletedChecksumTombstone ) {
            entry_map.erase( filename );
            continue;
        }

        entry_map[filename] = std::move( *entry );
    }
    if( !zs.good() ) {
        zs.e().throw_exception();
    }

    // Validate every member before writing anything. An overmap archive owns
    // exactly its named overmap, never an arbitrary path supplied by a save.
    if( expected_overmap && ( entry_map.size() != 1 ||
                             entry_map.begin()->first != *expected_overmap ) ) {
        throw std::runtime_error( "Overmap archive has unexpected members" );
    }
    for( const auto &entry : entry_map ) {
        const std::filesystem::path member = std::filesystem::u8path( entry.first );
        if( member.empty() || member.has_root_path() ||
            std::any_of( member.begin(), member.end(), []( const auto &part ) {
            return part == ".." || part == ".";
        } ) ) {
            throw std::runtime_error( "Archive contains an unsafe member path" );
        }
    }
    for( const std::pair<const std::string, ZzipEntry> &entry : entry_map ) {
        const std::string &filename = entry.second.path;
        const char *entry_base = entry.second.base;
        size_t frame_size = entry.second.size;

        std::cout << zzip_path_string << ": " << filename << " -> " << ( output_folder /
                  filename ).generic_u8string() <<
                  std::endl;

        unsigned long long file_size = ZSTD_decompressBound( entry_base, frame_size );
        std::vector<char> buf;
        buf.resize( file_size );
        size_t actual = ZSTD_decompressDCtx( ctx, buf.data(), file_size, entry_base, frame_size );
        if( ZSTD_isError( actual ) ) {
            size_t offset = zzip_contents.data() - entry_base;
            throw ZstdError( zzip_path, offset, actual, "Decompression error." ) ;
        }

        std::filesystem::path output_file = output_folder / filename;
        if( exclusive_output ) {
#if defined(_WIN32)
            FILE *out = _wfopen( output_file.c_str(), L"wbx" );
#else
            FILE *out = std::fopen( output_file.c_str(), "wbx" );
#endif
            if( !out ) {
                throw FsError( output_file, {}, "Unable to create new output file." );
            }
            const bool written = std::fwrite( buf.data(), 1, actual, out ) == actual;
            const bool closed = std::fclose( out ) == 0;
            if( !written || !closed ) {
                std::filesystem::remove( output_file );
                throw FsError( output_file, {}, "Unable to write output file." );
            }
            continue;
        }
        std::ofstream out{ output_file, std::ios::binary };
        if( !out ) {
            throw FsError( output_file, {}, "Unable to open output file." );
        }
        try {
            out.write( buf.data(), actual );
        } catch( std::exception &e ) {
            throw FsError( output_file, {}, std::string{ "Error writing output: " } + e.what() );
        }
    }
    return 0;
}

static int compress_to( std::filesystem::path const &zzip_path,
                        std::filesystem::path archive_filename,
                        std::filesystem::path input_file, std::filesystem::path const &dict )
{
    std::cout << "Compressing " << input_file.generic_u8string() << " -> " <<
              zzip_path.generic_u8string() << ":" << archive_filename.generic_u8string() <<
              std::endl;
    std::filesystem::path output_folder = zzip_path.parent_path();

    std::error_code ec;
    if( !std::filesystem::is_directory( output_folder ) &&
        ( !std::filesystem::create_directories( output_folder, ec ) || ec ) ) {
        throw FsError( output_folder, ec, "Unable to create output folder." );
    }

    std::string input_path_string = input_file.generic_u8string();
    std::vector<char> input_contents;
    {
        std::ifstream input{ input_path_string, std::ios::binary };
        if( !input ) {
            throw std::runtime_error( input_path_string + ": Unable to open input file." );
        }
        input.seekg( 0, std::ios_base::end );
        std::streamoff input_size = input.tellg();
        input.seekg( 0 );
        input_contents.resize( input_size );
        input.read( input_contents.data(), input_size );
    }

    std::string zzip_path_string = zzip_path.generic_u8string();
    std::vector<char> zzip_contents;
    bool zzip_exists = false;
    if( std::filesystem::is_regular_file( zzip_path, ec ) ) {
        zzip_exists = true;
        std::ifstream zip{ zzip_path, std::ios::binary };
        if( !zip ) {
            throw std::runtime_error( zzip_path_string + ": Unable to open zzip." );
        }
        zip.seekg( 0, std::ios_base::end );
        std::streamoff zzip_size = zip.tellg();
        zip.seekg( 0 );
        zzip_contents.resize( zzip_size );
        zip.read( zzip_contents.data(), zzip_size );
    } else if( std::filesystem::exists( zzip_path, ec ) || ec ) {
        throw FsError( zzip_path, ec, "Output is not a writeable file." );
    }

    ZSTD_CCtx *ctx = ZSTD_createCCtx();

    std::vector<char> dictionary;
    if( !dict.empty() ) {
        std::ifstream d{ dict, std::ios::binary };
        if( d ) {
            d.seekg( 0, std::ios_base::end );
            std::streamoff dict_size = d.tellg();
            d.seekg( 0 );

            dictionary.resize( dict_size );
            d.read( dictionary.data(), dict_size );
            ZSTD_CCtx_loadDictionary_byReference( ctx, dictionary.data(), dictionary.size() );
        } else {
            throw std::runtime_error( dict.generic_u8string() + ": Cannot open dictionary." );
        }
    }

    const char *after_last_entry_ptr = zzip_contents.data();
    std::map<std::string, std::pair<size_t, size_t>> entries;
    ZzipStream zs( zzip_path, zzip_contents );
    if( zzip_exists && !zs.good() ) {
        zs.e().throw_exception();
    }
    while( std::optional<ZzipEntry> entry = zs.next_entry() ) {
        std::cout << zzip_path.generic_u8string() << ":" << entry->path << std::endl;
        after_last_entry_ptr = entry->base + entry->size;
        if( entry->checksum == kDeletedChecksumTombstone ) {
            entries.erase( entry->path );
        } else {
            entries[entry->path] = { entry->offset, entry->encoded_size };
        }
    };
    if( zzip_exists && !zs.good() ) {
        zs.e().throw_exception();
    }

    size_t write_offset = zzip_contents.empty() ? 0 :
                          static_cast<size_t>( after_last_entry_ptr - zzip_contents.data() );
    if( zzip_exists ) {
        const auto index = checked_archive_index( zzip_contents );
        const size_t scanned_end = write_offset == 0 ? ZSTD_SKIPPABLEHEADERSIZE + 2 * sizeof( uint64_t ) :
                                   write_offset;
        if( !index || index->content_end != scanned_end || index->entries != entries ) {
            throw std::runtime_error( zzip_path_string + ": Refusing incomplete or unindexed archive scan." );
        }
    }

    // We have to add the `in` bit to avoid truncating the file, if it exists
    // But if it does not exist, we must omit it to create a new file.
    // Who designed this api.
    std::ofstream zip{ zzip_path, zzip_exists ? std::ios::binary | std::ios::in : std::ios::binary};
    if( !zip ) {
        throw std::runtime_error( zzip_path_string + ": Unable to open zzip for writing." );
    }

    // We are invalidating the current footer but may not overwrite it,
    // so overwrite the header instead.
    // This has the advantage of also working for freshly created zzips.
    std::vector<char> buf;
    buf.resize( ZSTD_SKIPPABLEHEADERSIZE + 2 * sizeof( uint64_t ) );

    std::array<uint64_t, 2> dummy{ 0, 0 };
    MEM_writeLE64( &dummy[1], XXH64( nullptr, 0,
                                     kCheckumSeed ) + 1 ); // Write an intentionally incorrect checksum.
    size_t header_size = ZSTD_writeSkippableFrame(
                             buf.data(),
                             buf.size(),
                             dummy.data(),
                             2 * sizeof( uint64_t ),
                             kFooterChecksumMagic
                         );
    if( ZSTD_isError( header_size ) ) {
        throw std::runtime_error( "How did this fail to write the header to a buffer?" );
    }
    zip.write( buf.data(), header_size );

    // Fast forward to where we need to write the new entry.
    if( write_offset == 0 ) {
        // Brand new zzip, skip to after the header.
        write_offset = header_size;
    }
    zip.seekp( write_offset );

    // Compress the file.
    size_t compress_bound = ZSTD_compressBound( input_contents.size() );
    buf.resize( compress_bound );
    size_t file_frame_size = ZSTD_compress2(
                                 ctx,
                                 buf.data(),
                                 buf.size(),
                                 input_contents.data(),
                                 input_contents.size()
                             );
    if( ZSTD_isError( file_frame_size ) ) {
        throw ZstdError( input_file, 0, file_frame_size, "Failed to compress input file." );
    }
    buf.resize( file_frame_size );
    // Write the filename frame
    {
        std::string filename_string = archive_filename.generic_u8string();
        std::vector<char> buf2;
        buf2.resize( ZSTD_SKIPPABLEHEADERSIZE + filename_string.size() );

        size_t filename_header_size = ZSTD_writeSkippableFrame(
                                          buf2.data(),
                                          buf2.size(),
                                          filename_string.data(),
                                          filename_string.size(),
                                          kEntryFileNameMagic
                                      );
        if( ZSTD_isError( filename_header_size ) ) {
            throw std::runtime_error( "How did this fail to write the filename header to a buffer?" );
        }
        zip.write( buf2.data(), filename_header_size );
    }

    // Then the checksum frame.
    {
        uint64_t checksum = XXH64( buf.data(), buf.size(), kCheckumSeed );
        std::vector<char> buf2;
        buf2.resize( ZSTD_SKIPPABLEHEADERSIZE + sizeof( uint64_t ) );
        uint64_t checksum_le = 0;
        MEM_writeLE64( &checksum_le, checksum );
        size_t checksum_header_size = ZSTD_writeSkippableFrame(
                                          buf2.data(),
                                          buf2.size(),
                                          reinterpret_cast<const char *>( &checksum_le ),
                                          sizeof( checksum_le ),
                                          kEntryChecksumMagic
                                      );
        zip.write( buf2.data(), checksum_header_size );
    }
    // And finally the compressed file.
    zip.write( buf.data(), buf.size() );
    const size_t new_entry_size = static_cast<size_t>( zip.tellp() ) - write_offset;
    entries[archive_filename.generic_u8string()] = { write_offset, new_entry_size };

    size_t content_end = 0;
    size_t total_content_size = 0;
    for( const auto &[name, location] : entries ) {
        ( void )name;
        content_end = std::max( content_end, location.first + location.second );
        total_content_size += location.second;
    }

    flexbuffers::Builder footer_builder;
    const size_t root = footer_builder.StartMap();
    const size_t entries_map = footer_builder.StartMap( kEntriesKey.data() );
    for( const auto &[name, location] : entries ) {
        const size_t entry_map = footer_builder.StartMap( name.c_str() );
        footer_builder.UInt( kEntryOffsetKey.data(), location.first );
        footer_builder.UInt( kEntryLenKey.data(), location.second );
        footer_builder.EndMap( entry_map );
    }
    footer_builder.EndMap( entries_map );
    const size_t meta_map = footer_builder.StartMap( kMetaKey.data() );
    footer_builder.UInt( kMetaContentEndKey.data(), content_end );
    footer_builder.UInt( kMetaTotalContentSizeKey.data(), total_content_size );
    footer_builder.EndMap( meta_map );
    footer_builder.EndMap( root );
    footer_builder.Finish();
    const auto &footer = footer_builder.GetBuffer();
    zip.seekp( content_end );
    zip.write( reinterpret_cast<const char *>( footer.data() ), footer.size() );

    std::array<uint64_t, 2> footer_header{};
    MEM_writeLE64( &footer_header[0], footer.size() );
    MEM_writeLE64( &footer_header[1], XXH64( footer.data(), footer.size(), kCheckumSeed ) );
    std::array<char, ZSTD_SKIPPABLEHEADERSIZE + 2 * sizeof( uint64_t )> footer_frame{};
    const size_t footer_frame_size = ZSTD_writeSkippableFrame(
                                         footer_frame.data(), footer_frame.size(), footer_header.data(),
                                         2 * sizeof( uint64_t ), kFooterChecksumMagic );
    if( ZSTD_isError( footer_frame_size ) ) {
        throw std::runtime_error( "How did this fail to write the footer header?" );
    }
    zip.seekp( 0 );
    zip.write( footer_frame.data(), footer_frame_size );
    zip.close();
    if( !zip ) {
        throw std::runtime_error( zzip_path_string + ": Failed to write zzip." );
    }
    std::filesystem::resize_file( zzip_path, content_end + footer.size(), ec );
    if( ec ) {
        throw FsError( zzip_path, ec, "Unable to truncate outdated footer data." );
    }

    return 0;
}

static std::filesystem::path assert_exists( std::filesystem::path f )
{
    if( !std::filesystem::exists( f ) ) {
        throw std::runtime_error( "Unable to find " + f.generic_u8string() );
    }
    return f;
}

static int handle_file_contextual( std::filesystem::path const &input_file, bool safe_overmap = false )
{
    auto [world_root, relative_input] = get_world_root_and_relative_content_path( input_file );
    std::vector<std::filesystem::path> parts;
    for( std::filesystem::path part : relative_input ) {
        parts.emplace_back( part );
    }
    if( safe_overmap && ( parts.size() != 2 || parts[0] != kOvermapsFolder ||
                          parts[1].extension() != kZzipExt ) ) {
        throw IDK( input_file );
    }

    std::filesystem::path dict = [world_root_ = world_root, &parts]() -> std::filesystem::path {
        if( parts[0] == kMapsFolder )
        {
            return assert_exists( world_root_ / kMapsDict );
        }
        if( parts[0] == kOvermapsFolder || parts[0].generic_u8string().find( "o." ) == 0 )
        {
            return assert_exists( world_root_ / kOvermapsDict );
        }
        if( parts[0].extension() == kMapMemoryExt )
        {
            return assert_exists( world_root_ / kMapMemoryDict );
        }
        return {};
    }();

    if( parts.back().extension() == kZzipExt ) {
        // Currently only support maps/, overmaps/, char.mm1/, and char.sav.zzip
        if( parts.size() > 2 ) {
            throw IDK( input_file );
        }

        std::filesystem::path world_relative_output_folder;
        if( parts[0] == kMapsFolder ) {
            // maps/x.y.z.zzip[a.b.c.map] -> maps/x.y.z/a.b.c.map
            world_relative_output_folder = relative_input;
            world_relative_output_folder.replace_extension( "" );
        }
        if( parts[0] == kOvermapsFolder ) {
            // overmaps/o.x.y.zzip[o.x.y] -> o.x.y
            static const std::regex overmap_name( R"(o\.-?[0-9]+\.-?[0-9]+\.zzip)" );
            if( !std::regex_match( parts.back().generic_u8string(), overmap_name ) ) {
                throw IDK( input_file );
            }
            world_relative_output_folder = "";
        }
        if( parts[0].extension() == kMapMemoryExt ) {
            // char.mm1/char.*.zzip[a.b.c.mmr] -> char.mm1/a.b.c.mmr
            world_relative_output_folder = parts[0];
        }

        const std::optional<std::string> expected_overmap = parts[0] == kOvermapsFolder ?
                std::optional<std::string>( parts.back().stem().generic_u8string() ) : std::nullopt;
        return decompress_to( world_root / relative_input, world_root / world_relative_output_folder,
                              dict, expected_overmap, safe_overmap );
    }

    std::filesystem::path entry_key;
    std::filesystem::path world_relative_zzip;

    if( parts[0] == kMapsFolder ) {
        if( parts.size() != 3 || parts[2].extension() != ".map" ) {
            throw IDK( input_file );
        }
        // maps/x.y.z/a.b.c.map -> maps/x.y.z.zzip[a.b.c.map]
        entry_key = parts[2];
        world_relative_zzip = kMapsFolder / parts[1];
    }
    if( parts[0].extension() == kMapMemoryExt ) {
        if( parts.size() != 2 || parts[1].extension() != ".mmr" ) {
            throw IDK( input_file );
        }
        // char.mm1/a.b.c.mmr -> char.mm1/char.mm1.cold.zzip[a.b.c.mmr]
        entry_key = parts[1];
        // We have to break this up to not mutate parts[0] in an undefined order by calling .concat
        world_relative_zzip = parts[0];
        world_relative_zzip /= parts[0];
        world_relative_zzip += ".cold";
    }
    if( entry_key.empty() && parts.size() > 1 ) {
        throw IDK( input_file );
    }
    if( parts[0].extension() == kSavExt ) {
        // char.sav -> char.sav.zzip[char.sav]
        entry_key = parts[0];
        world_relative_zzip = parts[0];
    }
    if( parts[0].generic_u8string().find( "o." ) == 0 ) {
        // o.x.y -> overmaps/o.x.y.zzip[o.x.y]
        entry_key = parts[0];
        world_relative_zzip = kOvermapsFolder / parts[0];
    }

    if( entry_key.empty() ) {
        throw IDK( input_file );
    }

    world_relative_zzip.concat( kZzipExt );
    return compress_to( world_root / world_relative_zzip, entry_key, world_root / relative_input,
                        dict );
}

int main( int argc, char **argv )
{
    const bool safe_overmap = argc == 3 && std::string_view( argv[1] ) == "--safe-overmap-v3";
    if( argc == 2 || safe_overmap ) {
        // If there's exactly one argument, it's 'something' that we need to deal with.
        // For example someone drag and dropping something onto the binary.
        // Use heuristics to figure out what to do.
        // For now we only support files, not folders.
        std::filesystem::path input_file{ argv[safe_overmap ? 2 : 1] };
        try {
            if( safe_overmap ) {
                reject_symlink_components( input_file );
            }
            if( !std::filesystem::is_regular_file( input_file ) ) {
                throw IDK( input_file );
            }
            if( safe_overmap && ( input_file.parent_path().filename() != kOvermapsFolder ||
                                  input_file.extension() != kZzipExt ) ) {
                throw IDK( input_file );
            }
            const int result = handle_file_contextual( input_file, safe_overmap );
            if( safe_overmap && result == 0 ) {
                std::cout << "CAOL_SAFE_OVERMAP_V3" << std::endl;
            }
            return result;
        } catch( const std::exception &e ) {
            std::cerr << "Unable to handle " << input_file << std::endl;
            std::cerr << e.what() << std::endl;
            return 1;
        }
    }
    return 0;
}
