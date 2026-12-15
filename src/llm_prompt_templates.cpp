#include "llm_prompt_templates.h"

#include <algorithm>
#include <filesystem>
#include <vector>

#include "cata_utility.h"
#include "debug.h"
#include "filesystem.h"
#include "path_info.h"

namespace
{

constexpr const char *llm_prompt_dirname = "llm_prompts";

std::filesystem::path llm_prompt_override_dir_path()
{
    return ( PATH_INFO::config_dir_path() / llm_prompt_dirname ).get_unrelative_path();
}

std::filesystem::path bundled_llm_prompt_dir_path()
{
    return ( PATH_INFO::datadir_path() / llm_prompt_dirname ).get_unrelative_path();
}

std::string invalid_content( std::string_view templ,
                             const std::vector<std::string_view> &required_tokens, bool exact )
{
    if( string_empty_or_whitespace( templ ) ) {
        return "empty prompt text";
    }
    if( exact ) {
        size_t pos = 0;
        while( pos < templ.size() ) {
            const size_t start = templ.find( "{{", pos );
            const size_t end = templ.find( "}}", pos );
            if( start == std::string_view::npos && end == std::string_view::npos ) {
                break;
            }
            if( end == std::string_view::npos || end < start ) {
                return "unmatched placeholder braces";
            }
            const std::string_view token = templ.substr( start, end + 2 - start );
            if( std::find( required_tokens.begin(), required_tokens.end(), token ) == required_tokens.end() ) {
                return "unknown placeholder";
            }
            pos = end + 2;
        }
    }
    for( const std::string_view token : required_tokens ) {
        if( templ.find( token ) == std::string_view::npos ) {
            return "missing " + std::string( token );
        }
    }
    return {};
}

void seed_llm_prompt_override_files( const std::initializer_list<const char *> &filenames )
{
    if( filenames.size() == 0 ) {
        return;
    }

    const std::filesystem::path override_dir = llm_prompt_override_dir_path();
    if( !assure_dir_exist( override_dir ) ) {
        return;
    }

    const std::filesystem::path bundled_dir = bundled_llm_prompt_dir_path();
    for( const char *filename : filenames ) {
        const std::filesystem::path source = bundled_dir / filename;
        const std::filesystem::path dest = override_dir / filename;
        if( file_exist( source ) && !file_exist( dest ) && assure_dir_exist( dest.parent_path() ) ) {
            copy_file( source.string(), dest.string() );
        }
    }
}

} // namespace

namespace llm_prompt_templates
{

std::string render( std::string templ,
                    const std::initializer_list<std::pair<std::string, std::string>> &replacements )
{
    std::string result;
    size_t start = 0;
    while( start < templ.size() ) {
        size_t next = std::string::npos;
        const std::pair<std::string, std::string> *replacement = nullptr;
        for( const auto &entry : replacements ) {
            if( !entry.first.empty() ) {
                const size_t position = templ.find( entry.first, start );
                if( position < next ) {
                    next = position;
                    replacement = &entry;
                }
            }
        }
        result.append( templ, start, next == std::string::npos ? next : next - start );
        if( !replacement ) {
            break;
        }
        result += replacement->second;
        start = next + replacement->first.size();
    }
    return result;
}

static std::string load_template( const std::string &filename, std::string_view fallback,
                                  const std::vector<std::string_view> &required_tokens, bool exact )
{
    for( const std::filesystem::path &path : {
             llm_prompt_override_dir_path() / filename,
             bundled_llm_prompt_dir_path() / filename
         } ) {
        if( !file_exist( path ) ) {
            continue;
        }
        const std::string templ = read_entire_file( path );
        const std::string problem = invalid_content( templ, required_tokens, exact );
        if( problem.empty() ) {
            return templ;
        }
        DebugLog( D_WARNING, DC_ALL ) << "Invalid LLM prompt " << path.string()
                                      << ": " << problem;
    }

    return std::string( fallback );
}

std::string load( const char *filename,
                  std::string_view fallback_template,
                  const std::initializer_list<std::string_view> &required_tokens,
                  const std::initializer_list<const char *> &seed_filenames )
{
    seed_llm_prompt_override_files( seed_filenames );
    return load_template( filename, fallback_template, required_tokens, false );
}

std::string render_section( const std::string &filename, std::string_view fallback,
                            const std::initializer_list<std::pair<std::string, std::string>> &slots )
{
    std::vector<std::string_view> required;
    for( const auto &slot : slots ) {
        required.push_back( slot.first );
    }
    std::string text = load_template( filename, fallback, required, true );
    // The caller owns separators. Never trim substituted dialogue or actor cards.
    while( !text.empty() && ( text.back() == '\n' || text.back() == '\r' ) ) {
        text.pop_back();
    }
    return render( std::move( text ), slots );
}

} // namespace llm_prompt_templates
