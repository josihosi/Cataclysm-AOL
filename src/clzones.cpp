#include "clzones.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <climits>
#include <functional>
#include <iosfwd>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include "activity_actor_definitions.h"
#include "avatar.h"
#include "calendar.h"
#include "cata_path.h"
#include "cata_utility.h"
#include "character.h"
#include "color.h"
#include "construction.h"
#include "construction_group.h"
#include "debug.h"
#include "field_type.h"
#include "flexbuffer_json.h"
#include "generic_factory.h"
#include "iexamine.h"
#include "input_popup.h"
#include "item.h"
#include "item_category.h"
#include "item_group.h"
#include "item_location.h"
#include "item_pocket.h"
#include "item_search.h"
#include "itype.h"
#include "json.h"
#include "localized_comparator.h"
#include "map.h"
#include "map_iterator.h"
#include "map_selector.h"
#include "memory_fast.h"
#include "output.h"
#include "path_info.h"
#include "string_formatter.h"
#include "translations.h"
#include "uilist.h"
#include "value_ptr.h"
#include "vehicle.h"
#include "visitable.h"
#include "vpart_position.h"
#include "talker.h"
#include "talker_zone.h"
#include "study_zone_ui.h"

static const faction_id faction_your_followers( "your_followers" );

static std::atomic<uint64_t> next_zone_identity { 0 };

static void reserve_zone_identity( const std::string &identity )
{
    constexpr std::string_view prefix = "zone-";
    if( identity.compare( 0, prefix.size(), prefix ) != 0 ) {
        return;
    }
    const char *const begin = identity.data() + prefix.size();
    const char *const end = identity.data() + identity.size();
    uint64_t value = 0;
    const auto parsed = std::from_chars( begin, end, value );
    if( parsed.ec != std::errc{} || parsed.ptr != end ||
        value == std::numeric_limits<uint64_t>::max() ) {
        return;
    }
    uint64_t current = next_zone_identity.load( std::memory_order_relaxed );
    while( current < value && !next_zone_identity.compare_exchange_weak(
               current, value, std::memory_order_relaxed ) ) {
    }
}

std::string zone_data::new_identity()
{
    return string_format( "zone-%llu",
                          static_cast<unsigned long long>( next_zone_identity.fetch_add( 1 ) + 1 ) );
}

void zone_data::note_semantic_mutation()
{
    semantic_revision = semantic_revision.value_or( 0 ) + 1;
}

static const flag_id json_flag_FIREWOOD( "FIREWOOD" );

static const item_category_id item_category_food( "food" );

static const itype_id itype_disassembly( "disassembly" );

static const zone_type_id zone_type_AUTO_DRINK( "AUTO_DRINK" );
static const zone_type_id zone_type_AUTO_EAT( "AUTO_EAT" );
static const zone_type_id zone_type_CAMP_FOOD( "CAMP_FOOD" );
static const zone_type_id zone_type_CAMP_STORAGE( "CAMP_STORAGE" );
static const zone_type_id zone_type_CONSTRUCTION_BLUEPRINT( "CONSTRUCTION_BLUEPRINT" );
static const zone_type_id zone_type_DISASSEMBLE( "DISASSEMBLE" );
static const zone_type_id zone_type_DISSECT( "DISSECT" );
static const zone_type_id zone_type_FARM_PLOT( "FARM_PLOT" );
static const zone_type_id zone_type_LOOT_AMMO( "LOOT_AMMO" );
static const zone_type_id zone_type_LOOT_BOOKS( "LOOT_BOOKS" );
static const zone_type_id zone_type_LOOT_CHEMICAL( "LOOT_CHEMICAL" );
static const zone_type_id zone_type_LOOT_CLOTHING( "LOOT_CLOTHING" );
static const zone_type_id zone_type_LOOT_CONTAINERS( "LOOT_CONTAINERS" );
static const zone_type_id zone_type_LOOT_CORPSE( "LOOT_CORPSE" );
static const zone_type_id zone_type_LOOT_CUSTOM( "LOOT_CUSTOM" );
static const zone_type_id zone_type_LOOT_DEFAULT( "LOOT_DEFAULT" );
static const zone_type_id zone_type_LOOT_DRINK( "LOOT_DRINK" );
static const zone_type_id zone_type_LOOT_DRUGS( "LOOT_DRUGS" );
static const zone_type_id zone_type_LOOT_FOOD( "LOOT_FOOD" );
static const zone_type_id zone_type_LOOT_GUNS( "LOOT_GUNS" );
static const zone_type_id zone_type_LOOT_IGNORE( "LOOT_IGNORE" );
static const zone_type_id zone_type_LOOT_ITEM_GROUP( "LOOT_ITEM_GROUP" );
static const zone_type_id zone_type_LOOT_MAGAZINES( "LOOT_MAGAZINES" );
static const zone_type_id zone_type_LOOT_MANUALS( "LOOT_MANUALS" );
static const zone_type_id zone_type_LOOT_PDRINK( "LOOT_PDRINK" );
static const zone_type_id zone_type_LOOT_PFOOD( "LOOT_PFOOD" );
static const zone_type_id zone_type_LOOT_SEEDS( "LOOT_SEEDS" );
static const zone_type_id zone_type_LOOT_SPARE_PARTS( "LOOT_SPARE_PARTS" );
static const zone_type_id zone_type_LOOT_TOOLS( "LOOT_TOOLS" );
static const zone_type_id zone_type_LOOT_UNSORTED( "LOOT_UNSORTED" );
static const zone_type_id zone_type_LOOT_WOOD( "LOOT_WOOD" );
static const zone_type_id zone_type_NO_AUTO_PICKUP( "NO_AUTO_PICKUP" );
static const zone_type_id zone_type_NO_NPC_PICKUP( "NO_NPC_PICKUP" );
static const zone_type_id zone_type_SOURCE_FIREWOOD( "SOURCE_FIREWOOD" );
static const zone_type_id zone_type_STRIP_CORPSES( "STRIP_CORPSES" );
static const zone_type_id zone_type_STUDY_ZONE( "STUDY_ZONE" );
static const zone_type_id zone_type_UNLOAD_ALL( "UNLOAD_ALL" );

const std::vector<zone_type_id> ignorable_zone_types = {
    zone_type_AUTO_EAT,
    zone_type_AUTO_DRINK,
    zone_type_DISASSEMBLE,
    zone_type_SOURCE_FIREWOOD,
};

static const std::unordered_map< std::string, zone_type_id> legacy_zone_types = {
    {"zone_disassemble", zone_type_DISASSEMBLE},
    {"zone_strip", zone_type_STRIP_CORPSES},
    {"zone_unload_all", zone_type_UNLOAD_ALL}
};

zone_manager::zone_manager()
{
    for( const zone_type &zone : zone_type::get_all() ) {
        types.emplace( zone.id, zone );
    }
}

void zone_manager::clear()
{
    ++area_revision;
    zones.clear();
    added_vzones.clear();
    changed_vzones.clear();
    removed_vzones.clear();
    // Do not clear types since it is needed for the next games.
    area_cache.clear();
    vzone_cache.clear();
    filter_cache.clear();
}

const std::function<bool( const item & )> &zone_manager::cached_item_filter(
    const std::string &filter ) const
{
    if( const int cur_lang_ver = detail::get_current_language_version();
        cur_lang_ver != filter_cache_lang_version ) {
        filter_cache_lang_version = cur_lang_ver;
        filter_cache.clear();
    }
    auto iter = filter_cache.find( filter );
    if( iter == filter_cache.end() ) {
        iter = filter_cache.emplace( filter, item_filter_from_string( filter ) ).first;
    }
    return iter->second;
}

std::string zone_type::name() const
{
    return name_.translated();
}

std::string zone_type::desc() const
{
    return desc_.translated();
}

field_type_str_id zone_type::get_field() const
{
    return field_;
}

namespace
{
generic_factory<zone_type> zone_type_factory( "zone_type" );
} // namespace

template<>
const zone_type &string_id<zone_type>::obj() const
{
    return zone_type_factory.obj( *this );
}

template<>
bool string_id<zone_type>::is_valid() const
{
    return zone_type_factory.is_valid( *this );
}

const std::vector<zone_type> &zone_type::get_all()
{
    return zone_type_factory.get_all();
}

void zone_type::load_zones( const JsonObject &jo, const std::string &src )
{
    zone_type_factory.load( jo, src );
}

void zone_type::finalize_all()
{
    zone_type_factory.finalize();
}

void zone_type::reset()
{
    zone_type_factory.reset();
}

void zone_type::load( const JsonObject &jo, std::string_view )
{
    mandatory( jo, was_loaded, "name", name_ );
    mandatory( jo, was_loaded, "id", id );
    mandatory( jo, was_loaded, "display_field", field_ );
    optional( jo, was_loaded, "description", desc_, translation() );
    optional( jo, was_loaded, "can_be_personal", can_be_personal );
    optional( jo, was_loaded, "hidden", hidden );
}

shared_ptr_fast<zone_options> zone_options::create( const zone_type_id &type )
{
    if( type == zone_type_FARM_PLOT ) {
        return make_shared_fast<plot_options>();
    } else if( type == zone_type_CONSTRUCTION_BLUEPRINT ) {
        return make_shared_fast<blueprint_options>();
    } else if( type == zone_type_LOOT_CUSTOM || type == zone_type_LOOT_ITEM_GROUP ) {
        return make_shared_fast<loot_options>();
    } else if( type == zone_type_UNLOAD_ALL ) {
        return make_shared_fast<unload_options>();
    } else if( type == zone_type_STUDY_ZONE ) {
        return make_shared_fast<study_zone_options>();
    } else if( std::find( ignorable_zone_types.begin(), ignorable_zone_types.end(),
                          type ) != ignorable_zone_types.end() ) {
        return make_shared_fast<ignorable_options>();
    }

    return make_shared_fast<zone_options>();
}

bool zone_options::is_valid( const zone_type_id &type, const zone_options &options )
{
    if( type == zone_type_FARM_PLOT ) {
        return dynamic_cast<const plot_options *>( &options ) != nullptr;
    } else if( type == zone_type_CONSTRUCTION_BLUEPRINT ) {
        return dynamic_cast<const blueprint_options *>( &options ) != nullptr;
    } else if( type == zone_type_LOOT_CUSTOM || type == zone_type_LOOT_ITEM_GROUP ) {
        return dynamic_cast<const loot_options *>( &options ) != nullptr;
    } else if( type == zone_type_UNLOAD_ALL ) {
        return dynamic_cast<const unload_options *>( &options ) != nullptr;
    } else if( type == zone_type_STUDY_ZONE ) {
        return dynamic_cast<const study_zone_options *>( &options ) != nullptr;
    } else if( std::find( ignorable_zone_types.begin(), ignorable_zone_types.end(),
                          type ) != ignorable_zone_types.end() ) {
        return dynamic_cast<const ignorable_options *>( &options ) != nullptr;
    }

    // ensure options is not derived class for the rest of zone types
    return !options.has_options();
}

construction_id blueprint_options::get_final_construction(
    const std::vector<construction> &list_constructions,
    const construction_id &idx,
    std::set<construction_id> &skip_index
)
{
    const construction &con = idx.obj();
    if( con.post_terrain.empty() ) {
        return idx;
    }

    for( int i = 0; i < static_cast<int>( list_constructions.size() ); ++i ) {
        if( construction_id( i ) == idx || skip_index.find( construction_id( i ) ) != skip_index.end() ) {
            continue;
        }
        const construction &con_next = list_constructions[i];
        if( con_next.is_blacklisted() ) {
            continue;
        }
        if( con.group == con_next.group &&
            ( con_next.pre_terrain.find( con.post_terrain ) != con_next.pre_terrain.end() ) ) {
            skip_index.insert( idx );
            return get_final_construction( list_constructions, construction_id( i ), skip_index );
        }
    }

    return idx;
}

blueprint_options::query_con_result blueprint_options::query_con()
{
    construction_id con_index = construction_menu( true );
    if( con_index.is_valid() ) {
        const std::vector<construction> &list_constructions = get_constructions();
        std::set<construction_id> skip_index;
        con_index = get_final_construction( list_constructions, con_index, skip_index );

        const construction &chosen = con_index.obj();

        const construction_group_str_id &chosen_group = chosen.group;
        const std::string &chosen_mark = chosen.post_terrain;

        if( con_index != index || chosen_group != group || chosen_mark != mark ) {
            group = chosen_group;
            mark = chosen_mark;
            index = con_index;
            return changed;
        } else {
            return successful;
        }
    } else {
        return canceled;
    }
}

ignorable_options::query_ignorable_result ignorable_options::query_ignorable()
{
    ignore_contents = query_yn( _( "Ignore items in this area when sorting?" ) );
    return changed;
}

loot_options::query_loot_result loot_options::query_loot()
{
    string_input_popup_imgui input_popup( 55, mark );
    input_popup.set_label( _( "Filter:" ) );
    input_popup.set_description( item_filter_rule_string( item_filter_type::FILTER ) + "\n\n",
                                 c_white, /*monofont=*/ true );
    input_popup.set_identifier( "item_filter" );
    mark = input_popup.query();
    return changed;
}

unload_options::query_unload_result unload_options::query_unload()
{
    molle = query_yn( _( "Detach MOLLE attached pouches?" ) );
    mods = query_yn(
               _( "Detach mods from weapons?  (Be careful as you may not have the skills to reattach them)" ) );
    sparse_only = query_yn( string_format(
                                _( "Avoid unloading items stacks (not charges) greater than a certain amount?  (Amount defined in next window)" ) ) );
    if( sparse_only ) {
        int threshold = 20;
        if( query_int( threshold, true,
                       _( "What is the maximum stack size to unload?" ) ) ) {
            if( sparse_threshold < 1 ) {
                sparse_threshold = 1;
            } else {
                sparse_threshold = threshold;
            }
        } else {
            return canceled;
        }
    }
    always_unload = query_yn(
                        _( "Always unload?  (Unload even if the container has a valid sorting location)" ) );
    return changed;
}

plot_options::query_seed_result plot_options::query_seed()
{
    Character &player_character = get_player_character();
    std::vector<item_location> seed_inv = player_character.cache_get_items_with( "is_seed",
                                          &item::is_seed );
    zone_manager &mgr = zone_manager::get_manager();
    map &here = get_map();
    const std::unordered_set<tripoint_abs_ms> zone_src_set =
        mgr.get_near( zone_type_LOOT_SEEDS, here.get_abs( player_character.pos_bub() ),
                      MAX_VIEW_DISTANCE );
    for( const tripoint_abs_ms &elem : zone_src_set ) {
        tripoint_bub_ms elem_loc = here.get_bub( elem );
        for( item &it : here.i_at( elem_loc ) ) {
            if( it.is_seed() ) {
                seed_inv.emplace_back( map_cursor( elem_loc ), &it );
            }
        }
    }
    std::vector<seed_tuple> seed_entries = iexamine::get_seed_entries( seed_inv );
    seed_entries.emplace( seed_entries.begin(), itype_id::NULL_ID(), _( "No seed" ), 0 );

    int seed_index = iexamine::query_seed( seed_entries );

    if( seed_index > 0 && seed_index < static_cast<int>( seed_entries.size() ) ) {
        const auto &seed_entry = seed_entries[seed_index];
        const itype_id &new_seed = std::get<0>( seed_entry );
        itype_id new_mark;

        item it = item( new_seed );
        if( it.is_seed() ) {
            new_mark = it.type->seed->fruit_id;
        } else {
            new_mark = seed;
        }

        if( new_seed != seed || new_mark != mark ) {
            seed = new_seed;
            mark = new_mark;
            return changed;
        } else {
            return successful;
        }
    } else if( seed_index == 0 ) {
        // No seeds
        if( !seed.is_empty() || !mark.is_empty() ) {
            seed = itype_id();
            mark = itype_id();
            return changed;
        } else {
            return successful;
        }
    } else {
        return canceled;
    }
}

bool plot_options::query_fertilizer()
{
    std::optional<itype_id> selected_fertilizer =
        multi_farm_activity_actor::query_fertilizer( get_player_character() );
    itype_id previous_fertilizer = fertilizer;
    if( !selected_fertilizer ) {
        fertilizer = itype_id();
    } else {
        fertilizer = *selected_fertilizer;
    }
    return previous_fertilizer != fertilizer;
}

bool blueprint_options::query_at_creation()
{
    return query_con() != canceled;
}

bool ignorable_options::query_at_creation()
{
    return query_ignorable() != canceled;
}

bool loot_options::query_at_creation()
{
    return query_loot() != canceled;
}

bool plot_options::query_at_creation()
{
    return query_seed() != canceled;
}

bool unload_options::query_at_creation()
{
    return query_unload() != canceled;
}

bool blueprint_options::query()
{
    return query_con() == changed;
}

bool ignorable_options::query()
{
    return query_ignorable() == changed;
}

bool loot_options::query()
{
    return query_loot() == changed;
}

bool plot_options::query()
{
    plot_options::query_seed_result query_seed_result = query_seed();
    bool query_fertilizer_result = query_fertilizer();
    return query_seed_result == changed || query_fertilizer_result;
}

bool unload_options::query()
{
    return query_unload() == changed;
}

std::string blueprint_options::get_zone_name_suggestion() const
{
    if( group ) {
        return group->name();
    }

    return _( "No construction" );
}

std::string loot_options::get_zone_name_suggestion() const
{
    if( !mark.empty() ) {
        return string_format( _( "Loot: Custom: %s" ), mark );
    }
    return _( "Loot: Custom: No Filter" );
}

std::string plot_options::get_zone_name_suggestion() const
{
    if( !seed.is_empty() ) {
        const itype_id type = itype_id( seed );
        item it = item( type );
        if( it.is_seed() ) {
            return it.type->seed->plant_name.translated();
        } else {
            return item::nname( type );
        }
    }

    return _( "No seed" );
}

std::string unload_options::get_zone_name_suggestion() const
{

    return string_format( "%s%s%s%s%s", _( "Unload: " ),
                          mods ? _( "mods, " ) : "",
                          molle ? _( "MOLLE, " ) : "",
                          sparse_only ? string_format( _( "ignore stacks over %i, " ), sparse_threshold ) : "",
                          always_unload ? _( "unload all" ) : _( "unload unmatched" ) );
}

std::vector<std::pair<std::string, std::string>> blueprint_options::get_descriptions() const
{
    std::vector<std::pair<std::string, std::string>> options =
                std::vector<std::pair<std::string, std::string>>();
    options.emplace_back( _( "Construct: " ),
                          group ? group->name() : _( "No Construction" ) );

    return options;
}

std::vector<std::pair<std::string, std::string>> ignorable_options::get_descriptions() const
{
    std::vector<std::pair<std::string, std::string>> options;
    options.emplace_back( _( "Ignore contents: " ),
                          string_format( "%s", ignore_contents ? _( "True" ) : _( "False" ) ) );
    return options;
}

std::vector<std::pair<std::string, std::string>> loot_options::get_descriptions() const
{
    std::vector<std::pair<std::string, std::string>> options;
    options.emplace_back( _( "Filter: " ),
                          !mark.empty() ? mark : _( "No filter" ) );

    return options;
}

std::vector<std::pair<std::string, std::string>> plot_options::get_descriptions() const
{
    auto options = std::vector<std::pair<std::string, std::string>>();
    options.emplace_back(
        _( "Plant seed: " ),
        !seed.is_empty() ? item::nname( itype_id( seed ) ) : _( "No seed" ) );

    return options;
}

std::vector<std::pair<std::string, std::string>> unload_options::get_descriptions() const
{
    std::vector<std::pair<std::string, std::string>> options;
    options.emplace_back( _( "Unload: " ),
                          string_format( "%s%s%s%s",
                                         mods ? _( "mods " ) : "",
                                         molle ? _( "MOLLE " ) : "",
                                         sparse_only ? string_format( _( "ignore stacks over %i, " ), sparse_threshold ) : "",
                                         always_unload ? _( "unload all" ) : _( "unload unmatched" ) ) );

    return options;
}

void blueprint_options::serialize( JsonOut &json ) const
{
    json.member( "mark", mark );
    json.member( "group", group );
    json.member( "index", index.id() );
}

void blueprint_options::deserialize( const JsonObject &jo_zone )
{
    jo_zone.read( "mark", mark );
    jo_zone.read( "group", group );
    if( jo_zone.has_int( "index" ) ) {
        // Oops, saved incorrectly as an int id by legacy code. Just load it and hope for the best
        index = construction_id( jo_zone.get_int( "index" ) );
    } else {
        index = construction_str_id( jo_zone.get_string( "index" ) ).id();
    }
}

void ignorable_options::serialize( JsonOut &json ) const
{
    json.member( "ignore_contents", ignore_contents );
}

void ignorable_options::deserialize( const JsonObject &jo_zone )
{
    jo_zone.read( "ignore_contents", ignore_contents );
}

void loot_options::serialize( JsonOut &json ) const
{
    json.member( "mark", mark );
}

void loot_options::deserialize( const JsonObject &jo_zone )
{
    jo_zone.read( "mark", mark );
}

void plot_options::serialize( JsonOut &json ) const
{
    json.member( "mark", mark );
    json.member( "seed", seed );
    json.member( "fertilizer", fertilizer );
}

void plot_options::deserialize( const JsonObject &jo_zone )
{
    jo_zone.read( "mark", mark );
    jo_zone.read( "seed", seed );
    jo_zone.read( "fertilizer", fertilizer );
}

void unload_options::serialize( JsonOut &json ) const
{
    json.member( "mark", mark );
    json.member( "mods", mods );
    json.member( "molle", molle );
    json.member( "sparse_only", sparse_only );
    json.member( "sparse_threshold", sparse_threshold );
    json.member( "always_unload", always_unload );
}

void unload_options::deserialize( const JsonObject &jo_zone )
{
    jo_zone.read( "mark", mark );
    jo_zone.read( "mods", mods );
    jo_zone.read( "molle", molle );
    jo_zone.read( "sparse_only", sparse_only );
    jo_zone.read( "sparse_threshold", sparse_threshold );
    jo_zone.read( "always_unload", always_unload );
}

study_zone_options::query_study_result study_zone_options::query_study_skills()
{
    study_zone_ui_result result = query_study_zone_skills( npc_skill_preferences );
    switch( result ) {
        case study_zone_ui_result::canceled:
            return query_study_result::canceled;
        case study_zone_ui_result::changed:
            return query_study_result::changed;
        case study_zone_ui_result::successful:
            return query_study_result::successful;
        default:
            return query_study_result::canceled;
    }
}

bool study_zone_options::query_at_creation()
{
    return query_study_skills() != query_study_result::canceled;
}

bool study_zone_options::query()
{
    return query_study_skills() == query_study_result::changed;
}

std::string study_zone_options::get_zone_name_suggestion() const
{
    return _( "Study Zone" );
}

std::vector<std::pair<std::string, std::string>> study_zone_options::get_descriptions() const
{
    std::vector<std::pair<std::string, std::string>> descriptions;
    if( npc_skill_preferences.empty() ) {
        descriptions.emplace_back( _( "NPC Preferences:" ), _( "All NPCs read all skills" ) );
    } else {
        descriptions.emplace_back( _( "NPC Preferences:" ), string_format( _( "%zu NPCs configured" ),
                                   npc_skill_preferences.size() ) );
    }
    return descriptions;
}

void study_zone_options::serialize( JsonOut &json ) const
{
    json.member( "npc_skill_preferences" );
    json.start_object();
    for( const auto &pair : npc_skill_preferences ) {
        json.member( pair.first );
        json.start_array();
        for( const skill_id &skill : pair.second ) {
            json.write( skill );
        }
        json.end_array();
    }
    json.end_object();
}

void study_zone_options::deserialize( const JsonObject &jo_zone )
{
    npc_skill_preferences.clear();
    JsonObject npc_prefs_obj = jo_zone.get_object( "npc_skill_preferences" );
    npc_prefs_obj.allow_omitted_members();
    JsonValue npc_prefs_value = jo_zone.get_member( "npc_skill_preferences" );
    npc_prefs_value.read( npc_skill_preferences );
}

const std::set<skill_id> *study_zone_options::get_skill_preferences( const std::string &npc_name )
const
{
    std::map<std::string, std::set<skill_id>>::const_iterator it = npc_skill_preferences.find(
            npc_name );
    if( it == npc_skill_preferences.end() ) {
        return nullptr;
    }
    if( it->second.empty() ) {
        return nullptr;
    }
    return &it->second;
}

std::optional<std::string> zone_manager::query_name( const std::string &default_name ) const
{
    string_input_popup_imgui popup( 55, default_name );
    popup.set_label( _( "Zone name:" ) );
    std::string text = popup.query();
    if( popup.cancelled() ) {
        return {};
    } else {
        return text;
    }
}

std::optional<zone_type_id> zone_manager::query_type( bool personal,
        const zone_type_id &focus ) const
{
    const auto &types = get_manager().get_types();

    // Copy zone types into an array and sort by name
    std::vector<std::pair<zone_type_id, zone_type>> types_vec;
    // only add personal functioning zones for personal
    if( personal ) {
        for( const auto &tmp : types ) {
            if( tmp.second.can_be_personal ) {
                types_vec.emplace_back( tmp );
            }
        }
    } else {
        std::copy_if( types.begin(), types.end(), std::back_inserter( types_vec ),
        []( std::pair<zone_type_id, zone_type> const & it ) {
            return !it.first.is_valid() || !it.first->hidden;
        } );
    }
    std::sort( types_vec.begin(), types_vec.end(),
    []( const std::pair<zone_type_id, zone_type> &lhs, const std::pair<zone_type_id, zone_type> &rhs ) {
        return localized_compare( lhs.second.name(), rhs.second.name() );
    } );

    uilist as_m;
    as_m.desc_enabled = true;
    as_m.title = _( "Select zone type:" );

    size_t i = 0;
    for( const auto &pair : types_vec ) {
        const zone_type &type = pair.second;

        if( pair.first == focus ) {
            as_m.selected = i;
        }
        as_m.addentry_desc( i++, true, MENU_AUTOASSIGN, type.name(), wrap60( type.desc() ) );
    }

    as_m.query();
    if( as_m.ret < 0 ) {
        return {};
    }
    size_t index = as_m.ret;

    auto iter = types_vec.begin();
    std::advance( iter, index );

    return iter->first;
}

bool zone_data::set_name()
{
    const auto maybe_name = zone_manager::get_manager().query_name( name );
    if( maybe_name.has_value() ) {
        return set_name( *maybe_name );
    }
    return false;
}

bool zone_data::set_name( const std::string &new_name_arg )
{
    const std::string new_name = new_name_arg.empty() ? _( "<no name>" ) : new_name_arg;
    if( name == new_name ) {
        return false;
    }
    zone_manager::get_manager().zone_edited( *this );
    name = new_name;
    note_semantic_mutation();
    return true;
}

bool zone_data::set_type()
{
    const auto maybe_type = zone_manager::get_manager().query_type( is_personal );
    if( maybe_type.has_value() && maybe_type.value() != type ) {
        shared_ptr_fast<zone_options> new_options = zone_options::create( maybe_type.value() );
        if( new_options->query_at_creation() ) {
            return set_type( *maybe_type, new_options );
        }
    }
    // False positive from memory leak detection on shared_ptr_fast
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
    return false;
}

bool zone_data::set_type( const zone_type_id &new_type,
                          const shared_ptr_fast<zone_options> &new_options )
{
    if( new_type == type || !new_options ) {
        return false;
    }
    zone_manager::get_manager().zone_edited( *this );
    type = new_type;
    options = new_options;
    note_semantic_mutation();
    zone_manager::get_manager().cache_data();
    return true;
}

void zone_data::set_position( const std::pair<tripoint_abs_ms, tripoint_abs_ms> &position,
                              const bool manual, bool update_avatar, bool skip_cache_update, bool suppress_display_update )
{
    if( is_vehicle && manual ) {
        debugmsg( "Tried moving a lootzone bound to a vehicle part" );
        return;
    }

    if( is_personal ) {
        debugmsg( "Tried moving a personal lootzone to absolute location" );
        return;
    }

    bool adjust_display = is_displayed && !suppress_display_update;

    if( adjust_display ) {
        toggle_display();
    }

    if( start != position.first || end != position.second ) {
        start = position.first;
        end = position.second;
        note_semantic_mutation();
    }

    if( adjust_display ) {
        toggle_display();
    }

    if( !skip_cache_update ) {
        zone_manager::get_manager().cache_data( update_avatar );
    }
}

void zone_data::set_position( const std::pair<tripoint_rel_ms, tripoint_rel_ms> &position,
                              const bool manual, bool update_avatar, bool skip_cache_update, bool suppress_display_update )
{
    if( is_vehicle && manual ) {
        debugmsg( "Tried moving a lootzone bound to a vehicle part" );
        return;
    }

    if( !is_personal ) {
        debugmsg( "Tried moving a normal lootzone to relative location" );
        return;
    }

    bool adjust_display = is_displayed && !suppress_display_update;

    if( adjust_display ) {
        toggle_display();
    }

    if( personal_start != position.first || personal_end != position.second ) {
        personal_start = position.first;
        personal_end = position.second;
        note_semantic_mutation();
    }

    if( adjust_display ) {
        toggle_display();
    }

    if( !skip_cache_update ) {
        zone_manager::get_manager().cache_data( update_avatar );
    }
}

void zone_data::set_enabled( const bool enabled_arg )
{
    if( enabled != enabled_arg ) {
        zone_manager::get_manager().zone_edited( *this );
        enabled = enabled_arg;
        note_semantic_mutation();
    }
}

void zone_data::set_temporary_disabled( const bool enabled_arg )
{
    temporarily_disabled = enabled_arg;
}

// This operations can presumably be defined using templates. It should also already exist somewhere else.
static std::pair<tripoint_abs_ms, tripoint_abs_ms> get_corners( tripoint_abs_ms a,
        tripoint_abs_ms b )
{
    const tripoint_abs_ms start = tripoint_abs_ms( std::min( a.x(), b.x() ), std::min( a.y(), b.y() ),
                                  std::min( a.z(), b.z() ) );
    const tripoint_abs_ms end = tripoint_abs_ms( std::max( a.x(), b.x() ), std::max( a.y(), b.y() ),
                                std::max( a.z(), b.z() ) );
    return { start, end };
}

void zone_data::refresh_display() const
{
    if( this->is_vehicle ) {
        popup( colorize( _( "Zones tied to vehicles cannot be displayed" ), c_magenta ) );
        return;
    }

    std::unique_ptr<tinymap> p_update_tmap = std::make_unique<tinymap>();
    tinymap &update_tmap = *p_update_tmap;

    std::pair<tripoint_abs_ms, tripoint_abs_ms> bounds = get_corners( get_start_point(),
            get_end_point() );
    const tripoint_abs_ms start = bounds.first;
    const tripoint_abs_ms end = bounds.second;

    const tripoint_abs_omt omt_start_pos = coords::project_to<coords::omt>( start );
    const tripoint_abs_omt omt_end_pos = coords::project_to<coords::omt>( end );
    const tripoint_omt_ms start_remainder = tripoint_omt_ms( ( get_start_point() - coords::project_to
                                            < coords::ms >
                                            ( omt_start_pos ) ).raw() );
    const tripoint_omt_ms end_remainder = tripoint_omt_ms( ( get_end_point() - coords::project_to
                                          < coords::ms >
                                          ( omt_end_pos ) ).raw() );

    zone_type_id type = this->get_type();

    field_type_str_id field = fd_null;
    static const std::vector<zone_type> &all_zone_types = zone_type::get_all();
    for( const zone_type &zone : all_zone_types ) {
        if( zone.id == type ) {
            field = zone.get_field();
            break;
        }
    }

    if( field != fd_null ) {
        tripoint_omt_ms start_ms;
        tripoint_omt_ms end_ms;

        for( int i = omt_start_pos.x(); i <= omt_end_pos.x(); i++ ) {
            for( int k = omt_start_pos.y(); k <= omt_end_pos.y(); k++ ) {
                //  We assume the Z coordinate will remain fixed
                update_tmap.load( tripoint_abs_omt{ i, k, omt_start_pos.z() }, false );

                start_ms = tripoint_omt_ms( i > omt_start_pos.x() ? 0 : start_remainder.x(),
                                            k > omt_start_pos.y() ? 0 : start_remainder.y(), start_remainder.z() );
                end_ms = tripoint_omt_ms( i < omt_end_pos.x() ? SEEX * 2 - 1 : end_remainder.x(),
                                          k < omt_end_pos.y() ? SEEY * 2 - 1 : end_remainder.y(), end_remainder.z() );

                for( tripoint_omt_ms pt : update_tmap.points_in_rectangle( start_ms, end_ms ) ) {
                    if( is_displayed ) {
                        update_tmap.add_field( pt, field, 1, time_duration::from_turns( 0 ), false );
                    } else {
                        update_tmap.delete_field( pt, field );
                    }
                }
            }
        }
    }
}

void zone_data::toggle_display()
{
    if( this->is_vehicle ) {
        popup( colorize( _( "Zones tied to vehicles cannot be displayed" ), c_magenta ) );
        return;
    }

    is_displayed = !is_displayed;

    this->refresh_display();

    // Take care of the situation where parts of overlapping zones were erased by the toggling.
    if( !is_displayed ) {

        const point_abs_ms start = { std::min( this->start.x(), this->end.x() ),
                                     std::min( this->start.y(), this->end.y() )
                                   };

        const point_abs_ms end = { std::max( this->start.x(), this->end.x() ),
                                   std::max( this->start.y(), this->end.y() )
                                 };

        const inclusive_rectangle<point_abs_ms> zone_rectangle( start, end );

        for( zone_manager::ref_zone_data zone : zone_manager::get_manager().get_zones() ) {
            // Assumes zones are a single Z level only. Also, inclusive_cuboid doesn't have an overlap function...
            if( zone.get().get_is_displayed() && zone.get().get_type() == this->get_type() &&
                this->start.z() == zone.get().get_start_point().z() ) {
                const point_abs_ms candidate_begin = zone.get().get_start_point().xy();
                const point_abs_ms candidate_stop = zone.get().get_end_point().xy();

                const point_abs_ms candidate_start = { std::min( candidate_begin.x(),
                                                       candidate_stop.x() ),
                                                       std::min( candidate_begin.y(), candidate_stop.y() )
                                                     };

                const point_abs_ms candidate_end = { std::max( candidate_begin.x(),
                                                     candidate_stop.x() ),
                                                     std::max( candidate_begin.y(), candidate_stop.y() )
                                                   };

                const inclusive_rectangle<point_abs_ms> candidate_rectangle( candidate_start, candidate_end );

                if( zone_rectangle.overlaps( candidate_rectangle ) ) {
                    zone.get().refresh_display();
                }
            }
        }
    }
}

void zone_data::set_is_vehicle( const bool is_vehicle_arg )
{
    is_vehicle = is_vehicle_arg;
}

tripoint_abs_ms zone_data::get_center_point() const
{
    return midpoint( get_start_point(), get_end_point() );
}

std::string zone_manager::get_name_from_type( const zone_type_id &type ) const
{
    const auto &iter = types.find( type );
    if( iter != types.end() ) {
        return iter->second.name();
    }

    return "Unknown Type";
}

bool zone_manager::has_type( const zone_type_id &type ) const
{
    return types.count( type ) > 0;
}

bool zone_manager::has_defined( const zone_type_id &type, const faction_id &fac ) const
{
    const auto &type_iter = area_cache.find( zone_data::make_type_hash( type, fac ) );
    return type_iter != area_cache.end();
}

void zone_manager::cache_data( bool update_avatar )
{
    const auto previous = std::move( area_cache );
    area_cache.clear();
    avatar &player_character = get_avatar();
    tripoint_abs_ms cached_shift = player_character.pos_abs();
    for( zone_data &elem : zones ) {
        if( !elem.get_enabled() ) {
            continue;
        }

        // update the current cached locations for each personal zone
        // if we are flagged to update the locations with this cache
        if( elem.get_is_personal() && update_avatar ) {
            elem.update_cached_shift( cached_shift );
        }

        const std::string &type_hash = elem.get_type_hash();
        auto &cache = area_cache[type_hash];

        // Draw marked area
        for( const tripoint_abs_ms &p : tripoint_range<tripoint_abs_ms>(
                 elem.get_start_point(), elem.get_end_point() ) ) {
            cache.insert( p );
        }
    }
    if( previous != area_cache ) {
        ++area_revision;
    }
}

void zone_manager::reset_disabled()
{
    bool changed = false;
    for( zone_data &elem : zones ) {
        if( elem.get_temporarily_disabled() ) {
            elem.set_enabled( true );
            elem.set_temporary_disabled( false );
            changed = true;
        }
    }

    if( changed ) {
        cache_data();
    }
}

void zone_manager::cache_avatar_location()
{
    avatar &player_character = get_avatar();
    tripoint_abs_ms cached_shift = player_character.pos_abs();
    for( zone_data &elem : zones ) {
        // update the current cached locations for each personal zone
        if( elem.get_is_personal() ) {
            elem.update_cached_shift( cached_shift );
        }
    }
}

void zone_manager::cache_vzones( map *pmap )
{
    const auto previous = std::move( vzone_cache );
    vzone_cache.clear();
    map &here = pmap == nullptr ? get_map() : *pmap;
    auto vzones = here.get_vehicle_zones( here.get_abs_sub().z() );
    for( zone_data *elem : vzones ) {
        if( !elem->get_enabled() ) {
            continue;
        }

        const std::string &type_hash = elem->get_type_hash();
        auto &cache = vzone_cache[type_hash];

        // TODO: looks very similar to the above cache_data - maybe merge it?

        // Draw marked area
        for( const tripoint_abs_ms &p : tripoint_range<tripoint_abs_ms>(
                 elem->get_start_point(), elem->get_end_point() ) ) {
            cache.insert( p );
        }
    }
    if( previous != vzone_cache ) {
        ++area_revision;
    }
}

std::unordered_set<tripoint_abs_ms> zone_manager::get_point_set( const zone_type_id &type,
        const faction_id &fac ) const
{
    const auto &type_iter = area_cache.find( zone_data::make_type_hash( type, fac ) );
    if( type_iter == area_cache.end() ) {
        return std::unordered_set<tripoint_abs_ms>();
    }

    return type_iter->second;
}

std::unordered_set<tripoint_bub_ms> zone_manager::get_point_set_loot( const tripoint_abs_ms &where,
        int radius, const faction_id &fac ) const
{
    return get_point_set_loot( where, radius, false, fac );
}

std::unordered_set<tripoint_bub_ms> zone_manager::get_point_set_loot( const tripoint_abs_ms &where,
        int radius, bool npc_search, const faction_id &fac ) const
{
    std::unordered_set<tripoint_bub_ms> res;
    map &here = get_map();
    for( const auto &cache : area_cache ) {
        zone_type_id type = zone_data::unhash_type( cache.first );
        faction_id z_fac = zone_data::unhash_fac( cache.first );
        if( fac == z_fac && type.str().substr( 0, 4 ) == "LOOT" ) {
            for( const tripoint_abs_ms &point : cache.second ) {
                if( square_dist( where, point ) <= radius ) {
                    res.emplace( here.get_bub( point ) );
                }
            }
        }
    }
    for( const auto &cache : vzone_cache ) {
        zone_type_id type = zone_data::unhash_type( cache.first );
        faction_id z_fac = zone_data::unhash_fac( cache.first );
        if( fac == z_fac && type.str().substr( 0, 4 ) == "LOOT" ) {
            for( const tripoint_abs_ms &point : cache.second ) {
                if( square_dist( where, point ) <= radius ) {
                    res.emplace( here.get_bub( point ) );
                }
            }
        }
    }

    if( npc_search ) {
        for( const auto &cache : vzone_cache ) {
            zone_type_id type = zone_data::unhash_type( cache.first );
            if( type == zone_type_NO_NPC_PICKUP ) {
                for( const tripoint_abs_ms &point : cache.second ) {
                    res.erase( here.get_bub( point ) );
                }
            }
        }
    }

    return res;
}

std::unordered_set<tripoint_abs_ms> zone_manager::get_vzone_set( const zone_type_id &type,
        const faction_id &fac ) const
{
    //Only regenerate the vehicle zone cache if any vehicles have moved
    const auto &type_iter = vzone_cache.find( zone_data::make_type_hash( type, fac ) );
    if( type_iter == vzone_cache.end() ) {
        return std::unordered_set<tripoint_abs_ms>();
    }

    return type_iter->second;
}

bool zone_manager::has_terrain( const zone_type_id &type, const tripoint_abs_ms &where,
                                const faction_id &fac ) const
{
    const auto &it = area_cache.find( zone_data::make_type_hash( type, fac ) );
    return it != area_cache.end() && it->second.count( where ) > 0;
}

bool zone_manager::has_vehicle( const zone_type_id &type, const tripoint_abs_ms &where,
                                const faction_id &fac ) const
{
    const auto &it = vzone_cache.find( zone_data::make_type_hash( type, fac ) );
    return it != vzone_cache.end() && it->second.count( where ) > 0;
}

bool zone_manager::has( const zone_type_id &type, const tripoint_abs_ms &where,
                        const faction_id &fac ) const
{
    return has_terrain( type, where, fac ) || has_vehicle( type, where, fac );
}

bool zone_manager::has_near( const zone_type_id &type, const tripoint_abs_ms &where, int range,
                             const faction_id &fac ) const
{
    const auto &point_set = get_point_set( type, fac );
    for( const tripoint_abs_ms &point : point_set ) {
        if( square_dist( point, where ) <= range ) {
            return true;
        }
    }

    const auto &vzone_set = get_vzone_set( type, fac );
    for( const tripoint_abs_ms &point : vzone_set ) {
        if( point.z() == where.z() ) {
            if( square_dist( point, where ) <= range ) {
                return true;
            }
        }
    }

    return false;
}

std::vector<zone_data const *> zone_manager::get_near_zones( const zone_type_id &type,
        const tripoint_abs_ms &where, int range,
        const faction_id &fac, map *target ) const
{
    std::vector<zone_data const *> ret;
    for( const zone_data &zone : zones ) {
        if( square_dist( zone.get_center_point(), where ) <= range && zone.get_type() == type &&
            zone.get_faction() == fac ) {
            ret.emplace_back( &zone );
        }
    }

    map &here = target ? *target : get_map();
    auto vzones = here.get_vehicle_zones( here.get_abs_sub().z() );
    for( const zone_data *zone : vzones ) {
        if( square_dist( zone->get_center_point(), where ) <= range && zone->get_type() == type &&
            zone->get_faction() == fac ) {
            ret.emplace_back( zone );
        }
    }

    return ret;
}

bool zone_manager::has_loot_dest_near( const tripoint_abs_ms &where ) const
{
    for( const auto &ztype : get_manager().get_types() ) {
        const zone_type_id &type = ztype.first;
        if( type == zone_type_CAMP_FOOD || type == zone_type_FARM_PLOT ||
            type == zone_type_LOOT_UNSORTED || type == zone_type_LOOT_IGNORE ||
            type == zone_type_CONSTRUCTION_BLUEPRINT ||
            type == zone_type_NO_AUTO_PICKUP || type == zone_type_NO_NPC_PICKUP ) {
            continue;
        }
        if( has_near( type, where ) ) {
            return true;
        }
    }
    return false;
}

const zone_data *zone_manager::get_zone_at( const tripoint_abs_ms &where,
        const zone_type_id &type, const faction_id &fac ) const
{
    std::vector<zone_data const *> ret = get_zones_at( where, type, fac );
    if( !ret.empty() ) {
        return ret.front();
    }

    return nullptr;
}

std::vector<zone_data const *> zone_manager::get_zones_at( const tripoint_abs_ms &where,
        const zone_type_id &type, const faction_id &fac ) const
{
    std::vector<zone_data const *> ret;
    for( const zone_data &zone : zones ) {
        if( zone.has_inside( where ) && zone.get_type() == type && zone.get_faction() == fac ) {
            ret.emplace_back( &zone );
        }
    }
    map &here = get_map();
    auto vzones = here.get_vehicle_zones( here.get_abs_sub().z() );
    for( const zone_data *zone : vzones ) {
        if( zone->has_inside( where ) && zone->get_type() == type && zone->get_faction() == fac ) {
            ret.emplace_back( zone );
        }
    }
    return ret;
}

bool zone_manager::custom_loot_has( const tripoint_abs_ms &where, const item *it,
                                    const zone_type_id &ztype, const faction_id &fac,
                                    std::optional<bool> from_vehicle,
                                    std::unordered_map<const zone_data *, bool> *memo ) const
{
    std::vector<zone_data const *> const zones = get_zones_at( where, ztype, fac );
    if( zones.empty() || !it ) {
        return false;
    }
    item const *const check_it = it->this_or_single_content();
    for( zone_data const *zone : zones ) {
        if( !zone->get_enabled() ) {
            continue;
        }
        if( from_vehicle && zone->get_is_vehicle() != *from_vehicle ) {
            continue;
        }
        if( memo ) {
            const auto cached = memo->find( zone );
            if( cached != memo->end() ) {
                if( cached->second ) {
                    return true;
                }
                continue;
            }
        }

        loot_options const &options = dynamic_cast<const loot_options &>( zone->get_options() );
        std::string const filter_string = options.get_mark();
        bool has = false;
        if( ztype == zone_type_LOOT_CUSTOM ) {
            const std::function<bool( const item & )> &z = cached_item_filter( filter_string );
            has = z( *check_it ) || ( check_it != it && z( *it ) );
        } else if( ztype == zone_type_LOOT_ITEM_GROUP ) {
            has = item_group::group_contains_item( item_group_id( filter_string ),
                                                   check_it->typeId() ) ||
                  ( check_it != it &&
                    item_group::group_contains_item( item_group_id( filter_string ),
                            it->typeId() ) );
        }
        if( memo ) {
            memo->emplace( zone, has );
        }
        if( has ) {
            return true;
        }
    }

    return false;
}

std::unordered_set<tripoint_abs_ms> zone_manager::get_near( const zone_type_id &type,
        const tripoint_abs_ms &where, int range, const item *it, const faction_id &fac ) const
{
    const auto &point_set = get_point_set( type, fac );
    std::unordered_set<tripoint_abs_ms> near_point_set;
    // filtered zone answers the same for every tile it covers, and one zone can
    // cover hundreds of them
    std::unordered_map<const zone_data *, bool> filter_memo;

    for( const tripoint_abs_ms &point : point_set ) {
        if( square_dist( point, where ) <= range ) {
            if( ( type != zone_type_LOOT_CUSTOM && type != zone_type_LOOT_ITEM_GROUP ) ||
                ( it != nullptr && custom_loot_has( point, it, type, fac, std::nullopt,
                                                    &filter_memo ) ) ) {
                near_point_set.insert( point );
            }
        }
    }

    const auto &vzone_set = get_vzone_set( type, fac );
    for( const tripoint_abs_ms &point : vzone_set ) {
        if( point.z() == where.z() ) {
            if( square_dist( point, where ) <= range ) {
                if( ( type != zone_type_LOOT_CUSTOM && type != zone_type_LOOT_ITEM_GROUP ) ||
                    ( it != nullptr && custom_loot_has( point, it, type, fac, std::nullopt,
                                                        &filter_memo ) ) ) {
                    near_point_set.insert( point );
                }
            }
        }
    }

    return near_point_set;
}

std::optional<tripoint_abs_ms> zone_manager::get_nearest( const zone_type_id &type,
        const tripoint_abs_ms &where, int range, const faction_id &fac ) const
{
    if( range < 0 ) {
        return std::nullopt;
    }

    tripoint_abs_ms nearest_pos( INT_MIN, INT_MIN, INT_MIN );
    int nearest_dist = range + 1;
    const std::unordered_set<tripoint_abs_ms> &point_set = get_point_set( type, fac );
    for( const tripoint_abs_ms &p : point_set ) {
        int cur_dist = square_dist( p, where );
        if( cur_dist < nearest_dist ) {
            nearest_dist = cur_dist;
            nearest_pos = p;
            if( nearest_dist == 0 ) {
                return nearest_pos;
            }
        }
    }

    const std::unordered_set<tripoint_abs_ms> &vzone_set = get_vzone_set( type, fac );
    for( const tripoint_abs_ms &p : vzone_set ) {
        int cur_dist = square_dist( p, where );
        if( cur_dist < nearest_dist ) {
            nearest_dist = cur_dist;
            nearest_pos = p;
            if( nearest_dist == 0 ) {
                return nearest_pos;
            }
        }
    }
    if( nearest_dist > range ) {
        return std::nullopt;
    }
    return nearest_pos;
}

zone_type_id zone_manager::get_near_zone_type_for_item( const item &it,
        const tripoint_abs_ms &where, int range, const faction_id &fac ) const
{
    const item_category &cat = it.get_category_of_contents();

    if( has_near( zone_type_LOOT_CUSTOM, where, range, fac ) ) {
        if( !get_near( zone_type_LOOT_CUSTOM, where, range, &it, fac ).empty() ) {
            return zone_type_LOOT_CUSTOM;
        }
    }
    if( has_near( zone_type_LOOT_ITEM_GROUP, where, range, fac ) ) {
        if( !get_near( zone_type_LOOT_ITEM_GROUP, where, range, &it, fac ).empty() ) {
            return zone_type_LOOT_ITEM_GROUP;
        }
    }
    if( it.has_flag( json_flag_FIREWOOD ) ) {
        if( has_near( zone_type_LOOT_WOOD, where, range, fac ) ) {
            return zone_type_LOOT_WOOD;
        }
    }
    if( it.is_corpse() ) {
        if( has_near( zone_type_LOOT_CORPSE, where, range, fac ) ) {
            return zone_type_LOOT_CORPSE;
        }
        if( has_near( zone_type_DISSECT, where, range, fac ) ) {
            return zone_type_DISSECT;
        }
    }
    if( it.typeId() == itype_disassembly ) {
        if( has_near( zone_type_DISASSEMBLE, where, range, fac ) ) {
            return zone_type_DISASSEMBLE;
        }
    }

    std::optional<zone_type_id> zone_check_first = cat.priority_zone( it );
    if( zone_check_first && has_near( *zone_check_first, where, range, fac ) ) {
        return *zone_check_first;
    }

    std::optional<zone_type_id> zone_cat = cat.zone();
    if( zone_cat && has_near( *zone_cat, where, range, fac ) ) {
        return *cat.zone();
    }

    if( cat.get_id() == item_category_food ) {

        item_location it_food;
        bool perishable = false;
        // Look for food, and whether any contents which will spoil if left out.
        // Food crafts and food without comestible, like MREs, will fall down to LOOT_FOOD.
        item_location( map_cursor( where ), const_cast<item *>( &it ) ).visit_items( [&it_food,
        &perishable]( item_location node ) {
            if( node && node->is_food() ) {
                it_food = node;

                if( node->goes_bad() ) {
                    float spoil_multiplier = 1.0f;
                    if( node.has_parent() ) {
                        const item_pocket *parent_pocket = node.parent_item()->contained_where( *node );
                        if( parent_pocket ) {
                            spoil_multiplier = parent_pocket->spoil_multiplier();
                        }
                    }
                    if( spoil_multiplier > 0.0f ) {
                        perishable = true;
                    }
                }
            }
            return VisitResponse::NEXT;
        } );

        if( it_food.valid() ) {
            if( it_food->get_comestible()->comesttype == "DRINK" ) {
                if( perishable && has_near( zone_type_LOOT_PDRINK, where, range, fac ) ) {
                    if( !get_near( zone_type_LOOT_PDRINK, where, range, &it, fac ).empty() ) {
                        return zone_type_LOOT_PDRINK;
                    }
                } else if( has_near( zone_type_LOOT_DRINK, where, range, fac ) ) {
                    if( !get_near( zone_type_LOOT_DRINK, where, range, &it, fac ).empty() ) {
                        return zone_type_LOOT_DRINK;
                    }
                }
            }

            if( perishable && has_near( zone_type_LOOT_PFOOD, where, range, fac ) ) {
                if( !get_near( zone_type_LOOT_PFOOD, where, range, &it, fac ).empty() ) {
                    return zone_type_LOOT_PFOOD;
                }
            }
        }
        if( !get_near( zone_type_LOOT_FOOD, where, range, &it, fac ).empty() ) {
            return zone_type_LOOT_FOOD;
        }
    }

    if( has_near( zone_type_LOOT_DEFAULT, where, range, fac ) ) {
        if( !get_near( zone_type_LOOT_DEFAULT, where, range, &it, fac ).empty() ) {
            return zone_type_LOOT_DEFAULT;
        }
    }

    return zone_type_id::NULL_ID();
}

std::vector<zone_data> zone_manager::get_zones( const zone_type_id &type,
        const tripoint_abs_ms &where, const faction_id &fac ) const
{
    auto zones = std::vector<zone_data>();

    for( const zone_data &zone : this->zones ) {
        if( zone.get_type() == type && zone.get_faction() == fac ) {
            if( zone.has_inside( where ) ) {
                zones.emplace_back( zone );
            }
        }
    }

    return zones;
}

const zone_data *zone_manager::get_zone_at( const tripoint_abs_ms &where, bool loot_only,
        const faction_id &fac ) const
{
    map &here = get_map();

    auto const check = [&fac, loot_only, &where]( zone_data const & z ) {
        return z.get_faction() == fac &&
               ( !loot_only || z.get_type().str().substr( 0, 4 ) == "LOOT" ) &&
               z.has_inside( where );
    };
    for( auto it = zones.rbegin(); it != zones.rend(); ++it ) {
        if( check( *it ) ) {
            return &*it;
        }
    }
    auto const vzones = here.get_vehicle_zones( here.get_abs_sub().z() );
    for( zone_data *it : vzones ) {
        if( check( *it ) ) {
            return &*it;
        }
    }
    return nullptr;
}

const zone_data *zone_manager::get_bottom_zone(
    const tripoint_abs_ms &where, const faction_id &fac ) const
{
    for( auto it = zones.rbegin(); it != zones.rend(); ++it ) {
        const zone_data &zone = *it;
        if( zone.get_faction() != fac ) {
            continue;
        }

        if( zone.has_inside( where ) ) {
            return &zone;
        }
    }
    map &here = get_map();
    auto vzones = here.get_vehicle_zones( here.get_abs_sub().z() );
    for( auto it = vzones.rbegin(); it != vzones.rend(); ++it ) {
        const zone_data *zone = *it;
        if( zone->get_faction() != fac ) {
            continue;
        }

        if( zone->has_inside( where ) ) {
            return zone;
        }
    }

    return nullptr;
}

// CAREFUL: This function has the ability to move the passed in zone reference depending on
// which constructor of the key-value pair we use which depends on new_zone being an rvalue or lvalue and constness.
// If you are passing new_zone from a non-const iterator, be prepared for a move! This
// may break some iterators like map iterators if you are less specific!
void zone_manager::create_vehicle_loot_zone( vehicle &vehicle, const point_rel_ms &mount_point,
        zone_data &new_zone, map *pmap )
{
    //create a vehicle loot zone
    new_zone.set_is_vehicle( true );
    auto nz = vehicle.loot_zones.emplace( mount_point, new_zone );
    map &here = pmap == nullptr ? get_map() : *pmap;
    here.register_vehicle_zone( &vehicle, here.get_abs_sub().z() );
    added_vzones.push_back( &nz->second );
    cache_vzones( pmap );
}

void zone_manager::add( const std::string &name, const zone_type_id &type, const faction_id &fac,
                        const bool invert, const bool enabled, const tripoint_abs_ms &start,
                        const tripoint_abs_ms &end, const shared_ptr_fast<zone_options> &options,
                        bool silent, map *pmap )
{
    map &here = pmap == nullptr ? get_map() : *pmap;
    zone_data new_zone = zone_data( name, type, fac, invert, enabled, start, end, options );
    // only non personal zones can be vehicle zones
    optional_vpart_position const vp = here.veh_at( here.get_bub( start ) );
    if( vp && vp->vehicle().get_owner() == fac && vp.cargo() ) {
        // TODO:Allow for loot zones on vehicles to be larger than 1x1
        if( start == end &&
            ( silent || query_yn( _( "Bind this zone to the cargo part here?" ) ) ) ) {
            // TODO: refactor zone options for proper validation code
            if( !silent &&
                ( type == zone_type_FARM_PLOT || type == zone_type_CONSTRUCTION_BLUEPRINT ) ) {
                popup( _( "You cannot add that type of zone to a vehicle." ), PF_NONE );
                return;
            }

            create_vehicle_loot_zone( vp->vehicle(), vp->mount_pos(), new_zone, pmap );
            return;
        }
    }

    //Create a regular zone
    zones.push_back( new_zone );

    cache_data();
}

void zone_manager::add( const std::string &name, const zone_type_id &type, const faction_id &fac,
                        const bool invert, const bool enabled, const tripoint_rel_ms &start,
                        const tripoint_rel_ms &end, const shared_ptr_fast<zone_options> &options )
{
    zone_data new_zone = zone_data( name, type, fac, invert, enabled, start, end, options );

    //Create a regular zone
    zones.push_back( new_zone );
    num_personal_zones++;
    cache_data();
}

bool zone_manager::remove( zone_data &zone )
{
    for( auto it = zones.begin(); it != zones.end(); ++it ) {
        if( &zone == &*it ) {
            if( zone.get_is_displayed() ) {
                zone.toggle_display();
            }
            // if removing a personal zone reduce the number of counted personal zones
            if( it->get_is_personal() ) {
                num_personal_zones--;
            }
            zones.erase( it );
            return true;
        }
    }
    zone_data old_zone = zone_data( zone );
    //If the zone was previously edited this session
    //Move original data out of changed
    for( auto it = changed_vzones.begin(); it != changed_vzones.end(); ++it ) {
        if( it->second == &zone ) {
            old_zone = zone_data( it->first );
            changed_vzones.erase( it );
            break;
        }
    }
    bool added = false;
    //If the zone was added this session
    //remove from added, and don't add to removed
    for( auto it = added_vzones.begin(); it != added_vzones.end(); ++it ) {
        if( *it == &zone ) {
            added = true;
            added_vzones.erase( it );
            break;
        }
    }
    if( !added ) {
        removed_vzones.push_back( old_zone );
    }

    if( !get_map().deregister_vehicle_zone( zone ) ) {
        debugmsg( "Tried to remove a zone from an unloaded vehicle" );
        return false;
    }
    cache_vzones();
    return true;
}

void zone_manager::swap( zone_data &a, zone_data &b )
{
    if( a.get_is_vehicle() || b.get_is_vehicle() ) {
        //Current swap mechanic will change which vehicle the zone is on
        // TODO: track and update vehicle zone priorities?
        popup( _( "You cannot change the order of vehicle loot zones." ), PF_NONE );
        return;
    }
    std::swap( a, b );
}

namespace
{
void _rotate_zone( map &target_map, zone_data &zone, int turns )
{
    const point dim( SEEX * 2, SEEY * 2 );
    const tripoint_bub_ms a_start( 0, 0, target_map.get_abs_sub().z() );
    const tripoint_bub_ms a_end( SEEX * 2 - 1, SEEY * 2 - 1, a_start.z() );
    const tripoint_bub_ms z_start = target_map.get_bub( zone.get_start_point() );
    const tripoint_bub_ms z_end = target_map.get_bub( zone.get_end_point() );
    const inclusive_cuboid<tripoint_bub_ms> boundary( a_start, a_end );
    if( boundary.contains( z_start ) && boundary.contains( z_end ) ) {
        // don't rotate centered squares
        if( z_start.x() == z_start.y() && z_end.x() == z_end.y() &&
            z_start.x() + z_end.x() == a_end.x() ) {
            return;
        }
        point_bub_ms z_l_start = z_start.xy().rotate( turns, dim );
        point_bub_ms z_l_end = z_end.xy().rotate( turns, dim );
        tripoint_abs_ms first =
            target_map.get_abs( tripoint_bub_ms( std::min( z_l_start.x(), z_l_end.x() ),
                                std::min( z_l_start.y(), z_l_end.y() ),
                                z_start.z() ) );
        tripoint_abs_ms second =
            target_map.get_abs( tripoint_bub_ms( std::max( z_l_start.x(), z_l_end.x() ),
                                std::max( z_l_start.y(), z_l_end.y() ),
                                z_end.z() ) );
        zone.set_position( std::make_pair( first, second ), false, true, false, true );
    }
}

} // namespace

void zone_manager::rotate_zones( map &target_map, const int turns )
{
    if( turns == 0 ) {
        return;
    }

    for( zone_data &zone : zones ) {
        if( !zone.get_is_personal() && target_map.inbounds_z( zone.get_center_point().z() ) ) {
            _rotate_zone( target_map, zone, turns );
        }
    }

    for( int z_level = target_map.supports_zlevels() ? -OVERMAP_DEPTH : target_map.get_abs_sub().z();
         z_level <= ( target_map.supports_zlevels() ? OVERMAP_HEIGHT : target_map.get_abs_sub().z() );
         z_level++ ) {
        for( zone_data *zone : target_map.get_vehicle_zones( z_level ) ) {
            _rotate_zone( target_map, *zone, turns );
        }
    }
}

void zone_manager::repair_duplicate_identities( const std::vector<zone_data *> &loaded )
{
    std::unordered_set<std::string> reserved;
    std::unordered_map<std::string, zone_data *> preferred;
    for( zone_data *zone : loaded ) {
        reserved.insert( zone->identity );
        if( zone->identity.empty() ) {
            continue;
        }
        const auto existing = preferred.find( zone->identity );
        if( existing == preferred.end() ) {
            preferred.emplace( zone->identity, zone );
        } else if( !existing->second->identity_restored && zone->identity_restored ) {
            existing->second = zone;
        }
    }
    for( zone_data *zone : loaded ) {
        if( !zone->identity.empty() && preferred.at( zone->identity ) == zone ) {
            continue;
        }
        std::string replacement;
        do {
            replacement = zone_data::new_identity();
        } while( reserved.count( replacement ) != 0 );
        zone->identity = replacement;
        zone->identity_restored = false;
        reserved.insert( replacement );
    }
}

void zone_manager::ensure_unique_zone_identities()
{
    map &here = get_map();
    auto vzones = here.get_vehicle_zones( here.get_abs_sub().z() );
    std::vector<zone_data *> loaded;
    loaded.reserve( this->zones.size() + vzones.size() );
    for( zone_data &zone : this->zones ) {
        loaded.push_back( &zone );
    }
    loaded.insert( loaded.end(), vzones.begin(), vzones.end() );
    // Old saves may already contain duplicated IDs. Repair only duplicates,
    // retaining every zone and every unambiguous existing identity.
    repair_duplicate_identities( loaded );
}

std::vector<zone_manager::ref_zone_data> zone_manager::get_zones( const faction_id &fac )
{
    auto zones = std::vector<ref_zone_data>();

    for( zone_data &zone : this->zones ) {
        if( zone.get_faction() == fac ) {
            zones.emplace_back( zone );
        }
    }

    map &here = get_map();
    auto vzones = here.get_vehicle_zones( here.get_abs_sub().z() );

    for( zone_data *zone : vzones ) {
        if( zone->get_faction() == fac ) {
            zones.emplace_back( *zone );
        }
    }

    return zones;
}

std::vector<zone_manager::ref_const_zone_data> zone_manager::get_zones(
    const faction_id &fac ) const
{
    auto zones = std::vector<ref_const_zone_data>();

    for( const zone_data &zone : this->zones ) {
        if( zone.get_faction() == fac ) {
            zones.emplace_back( zone );
        }
    }

    map &here = get_map();
    auto vzones = here.get_vehicle_zones( here.get_abs_sub().z() );

    for( zone_data *zone : vzones ) {
        if( zone->get_faction() == fac ) {
            zones.emplace_back( *zone );
        }
    }

    return zones;
}

bool zone_manager::has_personal_zones() const
{
    // if there are more than 0 personal zones
    return num_personal_zones > 0;
}

bool zone_manager::has_nonpersonal( const zone_type_id &type,
                                    const tripoint_abs_ms &where,
                                    const faction_id &fac ) const
{
    for( const zone_data &z : zones ) {
        if( !z.get_is_personal() && z.get_enabled() && z.get_type() == type &&
            z.get_faction() == fac && z.has_inside( where ) ) {
            return true;
        }
    }
    return false;
}

void zone_manager::serialize( JsonOut &json ) const
{
    json.write( zones );
}

void zone_manager::deserialize( const JsonValue &jv )
{
    jv.read( zones );
    for( auto it = zones.begin(); it != zones.end(); ) {
        // need to keep track of number of personal zones on reload
        if( it->get_is_personal() ) {
            num_personal_zones++;
        }
        const zone_type_id zone_type = it->get_type();

        if( !has_type( zone_type ) ) {
            it = zones.erase( it );
            debugmsg( "Invalid zone type: %s", zone_type.c_str() );
        } else if( it->get_faction() != faction_your_followers ) {
            it = zones.erase( it );
        } else {
            ++it;
        }
    }
}

void zone_data::serialize( JsonOut &json ) const
{
    json.start_object();
    json.member( "name", name );
    json.member( "type", type );
    json.member( "faction", faction );
    json.member( "invert", invert );
    json.member( "enabled", enabled );
    json.member( "temporarily_disabled", temporarily_disabled );
    json.member( "is_vehicle", is_vehicle );
    json.member( "is_personal", is_personal );
    json.member( "cached_shift", cached_shift );
    if( is_personal ) {
        json.member( "start", personal_start );
        json.member( "end", personal_end );
    } else {
        json.member( "start", start );
        json.member( "end", end );
    }
    json.member( "is_displayed", is_displayed );
    json.member( "identity", identity );
    if( semantic_revision.has_value() ) {
        json.member( "semantic_revision", *semantic_revision );
    }
    options->serialize( json );
    json.end_object();
}

void zone_data::deserialize( const JsonObject &data )
{
    data.allow_omitted_members();
    if( data.has_member( "identity" ) ) {
        data.read( "identity", identity );
        identity_restored = !identity.empty();
        reserve_zone_identity( identity );
    } else {
        identity = zone_data::new_identity();
        identity_restored = false;
    }
    if( data.has_member( "semantic_revision" ) ) {
        int64_t revision = 0;
        data.read( "semantic_revision", revision );
        semantic_revision = revision;
    } else {
        semantic_revision.reset();
    }
    data.read( "name", name );
    // handle legacy zone types
    zone_type_id temp_type;
    data.read( "type", temp_type );
    const auto find_result = legacy_zone_types.find( temp_type.str() );
    if( find_result != legacy_zone_types.end() ) {
        type =  find_result->second;
    } else {
        type = temp_type;
    }
    if( data.has_member( "faction" ) ) {
        data.read( "faction", faction );
    } else {
        faction = your_fac;
    }
    data.read( "invert", invert );
    data.read( "enabled", enabled );
    data.read( "temporarily_disabled", temporarily_disabled );
    //Legacy support
    if( data.has_member( "is_vehicle" ) ) {
        data.read( "is_vehicle", is_vehicle );
    } else {
        is_vehicle = false;
    }
    if( data.has_member( "is_personal" ) ) {
        data.read( "is_personal", is_personal );
        data.read( "cached_shift", cached_shift );
    } else {
        is_personal = false;
        cached_shift = tripoint_abs_ms{};
    }
    //Legacy support
    if( data.has_member( "start_x" ) ) {
        tripoint_abs_ms s;
        tripoint_abs_ms e;
        data.read( "start_x", s.x() );
        data.read( "start_y", s.y() );
        data.read( "start_z", s.z() );
        data.read( "end_x", e.x() );
        data.read( "end_y", e.y() );
        data.read( "end_z", e.z() );
        if( is_personal ) {
            personal_start = tripoint_rel_ms( s.raw() );
            personal_end = tripoint_rel_ms( e.raw() );
        } else {
            start = s;
            end = e;
        }
    } else {
        if( is_personal ) {
            data.read( "start", personal_start );
            data.read( "end", personal_end );
        } else {
            data.read( "start", start );
            data.read( "end", end );
        }
    }
    if( data.has_member( "is_displayed" ) ) {
        data.read( "is_displayed", is_displayed );
    } else {
        is_displayed = false;
    }
    auto new_options = zone_options::create( type );
    new_options->deserialize( data );
    options = new_options;
}

namespace
{
cata_path _savefile( std::string const &suffix, bool player )
{
    if( player ) {
        return PATH_INFO::player_base_save_path() + string_format( ".zones%s.json", suffix );
    } else {
        return PATH_INFO::world_base_save_path() / string_format( "zones%s.json", suffix );
    }
}
} // namespace

bool zone_manager::save_zones( std::string const &suffix )
{
    cata_path const savefile = _savefile( suffix, true );

    added_vzones.clear();
    changed_vzones.clear();
    removed_vzones.clear();
    save_world_zones( suffix );
    return write_to_file( savefile, [&]( std::ostream & fout ) {
        JsonOut jsout( fout );
        serialize( jsout );
    }, _( "zones date" ) );
}

void zone_manager::load_zones( std::string const &suffix )
{
    ++area_revision;
    cata_path const savefile = _savefile( suffix, true );

    const auto reader = [this]( const JsonValue & jv ) {
        deserialize( jv );
    };
    if( !read_from_file_optional_json( savefile, reader ) ) {
        // If no such file or failed to load, clear zones.
        zones.clear();
    }
    load_world_zones( suffix );
    std::vector<zone_data *> loaded;
    loaded.reserve( zones.size() );
    for( zone_data &zone : zones ) {
        loaded.push_back( &zone );
    }
    repair_duplicate_identities( loaded );
    revert_vzones();
    added_vzones.clear();
    changed_vzones.clear();
    removed_vzones.clear();

    cache_data();
    cache_vzones();
}

bool zone_manager::save_world_zones( std::string const &suffix )
{
    cata_path const savefile = _savefile( suffix, false );
    std::vector<zone_data> tmp;
    std::copy_if( zones.begin(), zones.end(), std::back_inserter( tmp ), []( const zone_data & z ) {
        return z.get_faction() != faction_your_followers;
    } );
    return write_to_file( savefile, [&]( std::ostream & fout ) {
        JsonOut jsout( fout );
        jsout.write( tmp );
    }, _( "zones date" ) );
}

void zone_manager::load_world_zones( std::string const &suffix )
{
    cata_path const savefile = _savefile( suffix, false );
    std::vector<zone_data> tmp;
    read_from_file_optional_json( savefile, [&]( const JsonValue & jsin ) {
        jsin.read( tmp );
        for( auto it = tmp.begin(); it != tmp.end(); ) {
            const zone_type_id zone_type = it->get_type();
            if( !has_type( zone_type ) ) {
                it = tmp.erase( it );
                debugmsg( "Invalid zone type: %s", zone_type.c_str() );
            } else if( it->get_faction() == faction_your_followers ) {
                it = tmp.erase( it );
            } else {
                ++it;
            }
        }
        std::copy( tmp.begin(), tmp.end(), std::back_inserter( zones ) );
    } );
}

void zone_manager::zone_edited( zone_data &zone )
{
    if( zone.get_is_vehicle() ) {
        //Check if this zone has already been stored
        for( auto &changed_vzone : changed_vzones ) {
            if( &zone == changed_vzone.second ) {
                return;
            }
        }
        //Add it to the list of changed zones
        changed_vzones.emplace_back( zone_data( zone ), &zone );
    }
}

void zone_manager::revert_vzones()
{
    map &here = get_map();
    for( zone_data zone : removed_vzones ) {
        //Code is copied from add() to avoid yn query
        const tripoint_bub_ms pos = here.get_bub( zone.get_start_point() );
        if( const std::optional<vpart_reference> vp = here.veh_at( pos ).cargo() ) {
            zone.set_is_vehicle( true );
            vp->vehicle().loot_zones.emplace( vp->mount_pos(), zone );
            here.register_vehicle_zone( &vp->vehicle(), here.get_abs_sub().z() );
            cache_vzones();
        }
    }
    for( const auto &zpair : changed_vzones ) {
        *( zpair.second ) = zpair.first;
    }
    for( zone_data *zone : added_vzones ) {
        remove( *zone );
    }
}

void mapgen_place_zone( tripoint_abs_ms const &start, tripoint_abs_ms const &end,
                        zone_type_id const &type,
                        faction_id const &fac, std::string const &name, std::string const &filter,
                        map *pmap )
{
    zone_manager &mgr = zone_manager::get_manager();
    auto options = zone_options::create( type );
    tripoint_abs_ms const s_ = std::min( start, end );
    tripoint_abs_ms const e_ = std::max( start, end );
    if( type == zone_type_LOOT_CUSTOM || type == zone_type_LOOT_ITEM_GROUP ) {
        if( dynamic_cast<loot_options *>( &*options ) != nullptr ) {
            dynamic_cast<loot_options *>( &*options )->set_mark( filter );
        }
    }
    if( const auto ignorable = dynamic_cast<ignorable_options *>( &*options ) ) {
        ignorable->set_ignore_contents( false );
    }
    mgr.add( name, type, fac, false, true, s_, e_, options, true, pmap );
}

namespace
{
struct smart_zone_plan_entry {
    tripoint_abs_ms start;
    tripoint_abs_ms end;
    zone_type_id type;
    std::string name;
    std::string filter;
};

struct smart_zone_plan_context {
    map &here;
    zone_manager &mgr;
    faction_id fac;
    tripoint_abs_ms start;
    tripoint_abs_ms end;
    tripoint_abs_ms center;
    std::unordered_set<tripoint_abs_ms> reserved;
    std::vector<smart_zone_plan_entry> planned;
    std::vector<tripoint_abs_ms> main_anchors;
};

int smart_zone_manhattan_dist( const tripoint_abs_ms &a, const tripoint_abs_ms &b )
{
    return std::abs( a.x() - b.x() ) + std::abs( a.y() - b.y() ) + std::abs( a.z() - b.z() );
}

std::string smart_zone_tile_id( const map &here, const tripoint_abs_ms &p )
{
    const tripoint_bub_ms local = here.get_bub( p );
    const furn_id furn = here.furn( local );
    if( furn != furn_str_id( "f_null" ) ) {
        return furn.obj().id.str();
    }
    return here.ter( local ).obj().id.str();
}

bool smart_zone_id_has_any( const std::string &id,
                            const std::initializer_list<const char *> &needles )
{
    return std::any_of( needles.begin(), needles.end(), [&id]( const char *needle ) {
        return id.find( needle ) != std::string::npos;
    } );
}

bool smart_zone_has_non_storage_zone_at( zone_manager &mgr, const faction_id &fac,
        const tripoint_abs_ms &p )
{
    for( const zone_manager::ref_zone_data zone_ref : mgr.get_zones( fac ) ) {
        const zone_data &zone = zone_ref.get();
        if( zone.get_type() != zone_type_CAMP_STORAGE && zone.has_inside( p ) ) {
            return true;
        }
    }
    return false;
}

bool smart_zone_is_inside( const smart_zone_plan_context &ctx, const tripoint_abs_ms &p )
{
    return p.x() >= ctx.start.x() && p.x() <= ctx.end.x() &&
           p.y() >= ctx.start.y() && p.y() <= ctx.end.y() &&
           p.z() == ctx.start.z();
}

bool smart_zone_tile_is_claimable( const smart_zone_plan_context &ctx, const tripoint_abs_ms &p )
{
    return smart_zone_is_inside( ctx, p ) && !ctx.reserved.count( p ) &&
           !smart_zone_has_non_storage_zone_at( ctx.mgr, ctx.fac, p );
}

void smart_zone_reserve_tile( smart_zone_plan_context &ctx, const tripoint_abs_ms &p )
{
    ctx.reserved.insert( p );
}

void smart_zone_reserve_rect( smart_zone_plan_context &ctx,
                              const tripoint_abs_ms &start, const tripoint_abs_ms &end )
{
    for( int y = start.y(); y <= end.y(); ++y ) {
        for( int x = start.x(); x <= end.x(); ++x ) {
            ctx.reserved.emplace( tripoint_abs_ms( x, y, start.z() ) );
        }
    }
}

void smart_zone_plan_single( smart_zone_plan_context &ctx, const zone_type_id &type,
                             const tripoint_abs_ms &p, const std::string &name,
                             const std::string &filter = {} )
{
    ctx.planned.push_back( { p, p, type, name, filter } );
}

void smart_zone_plan_rect( smart_zone_plan_context &ctx, const zone_type_id &type,
                           const tripoint_abs_ms &start, const tripoint_abs_ms &end,
                           const std::string &name, const std::string &filter = {} )
{
    ctx.planned.push_back( { start, end, type, name, filter } );
}

std::vector<tripoint_abs_ms> smart_zone_sorted_points( const smart_zone_plan_context &ctx )
{
    std::vector<tripoint_abs_ms> points;
    points.reserve( ( ctx.end.x() - ctx.start.x() + 1 ) * ( ctx.end.y() - ctx.start.y() + 1 ) );
    for( int y = ctx.start.y(); y <= ctx.end.y(); ++y ) {
        for( int x = ctx.start.x(); x <= ctx.end.x(); ++x ) {
            points.emplace_back( x, y, ctx.start.z() );
        }
    }
    return points;
}

std::optional<tripoint_abs_ms> smart_zone_pick_point( const smart_zone_plan_context &ctx,
        const std::function<std::tuple<int, int, int, int>( const tripoint_abs_ms & )> &score_fn )
{
    std::vector<std::pair<std::tuple<int, int, int, int>, tripoint_abs_ms>> candidates;
    for( const tripoint_abs_ms &p : smart_zone_sorted_points( ctx ) ) {
        if( !smart_zone_tile_is_claimable( ctx, p ) ) {
            continue;
        }
        candidates.emplace_back( score_fn( p ), p );
    }
    if( candidates.empty() ) {
        return std::nullopt;
    }
    std::sort( candidates.begin(), candidates.end(),
    []( const auto & lhs, const auto & rhs ) {
        return lhs.first < rhs.first;
    } );
    return candidates.front().second;
}

std::optional<tripoint_abs_ms> smart_zone_pick_adjacent( const smart_zone_plan_context &ctx,
        const tripoint_abs_ms &origin )
{
    static const std::array<tripoint, 4> directions = {
        tripoint::east, tripoint::south, tripoint::west, tripoint::north
    };
    for( const tripoint &dir : directions ) {
        const tripoint_abs_ms p = origin + dir;
        if( smart_zone_tile_is_claimable( ctx, p ) ) {
            return p;
        }
    }
    return std::nullopt;
}

std::optional<tripoint_abs_ms> smart_zone_pick_near( const smart_zone_plan_context &ctx,
        const tripoint_abs_ms &origin, int min_dist,
        const std::function<bool( const tripoint_abs_ms & )> &extra_pred = nullptr )
{
    return smart_zone_pick_point( ctx, [&]( const tripoint_abs_ms & p ) {
        const int dist = smart_zone_manhattan_dist( origin, p );
        const int min_penalty = dist < min_dist ? 1000 : 0;
        const int pred_penalty = extra_pred && !extra_pred( p ) ? 1000 : 0;
        return std::make_tuple( min_penalty + pred_penalty, dist, p.y(), p.x() );
    } );
}

std::optional<std::pair<tripoint_abs_ms, tripoint_abs_ms>> smart_zone_pick_unsorted_rect(
            const smart_zone_plan_context &ctx )
{
    struct candidate_rect {
        tripoint_abs_ms start;
        tripoint_abs_ms end;
        int shape_order;
        int anchor_dist;
    };
    std::vector<candidate_rect> candidates;
    auto rect_ok = [&]( const tripoint_abs_ms & rect_start, const tripoint_abs_ms & rect_end ) {
        for( int y = rect_start.y(); y <= rect_end.y(); ++y ) {
            for( int x = rect_start.x(); x <= rect_end.x(); ++x ) {
                if( !smart_zone_tile_is_claimable( ctx, tripoint_abs_ms( x, y, rect_start.z() ) ) ) {
                    return false;
                }
            }
        }
        return true;
    };
    auto push_candidate = [&]( const tripoint_abs_ms & rect_start, const tripoint_abs_ms & rect_end,
    int shape_order ) {
        if( !rect_ok( rect_start, rect_end ) ) {
            return;
        }
        const tripoint_abs_ms rect_center( ( rect_start.x() + rect_end.x() ) / 2,
                                           ( rect_start.y() + rect_end.y() ) / 2,
                                           rect_start.z() );
        int anchor_dist = 0;
        if( !ctx.main_anchors.empty() ) {
            anchor_dist = INT_MAX;
            for( const tripoint_abs_ms &anchor : ctx.main_anchors ) {
                anchor_dist = std::min( anchor_dist, smart_zone_manhattan_dist( rect_center, anchor ) );
            }
        }
        candidates.push_back( { rect_start, rect_end, shape_order, anchor_dist } );
    };

    for( int y = ctx.start.y(); y <= ctx.end.y(); ++y ) {
        for( int x = ctx.start.x(); x + 8 <= ctx.end.x(); ++x ) {
            push_candidate( tripoint_abs_ms( x, y, ctx.start.z() ),
                            tripoint_abs_ms( x + 8, y, ctx.start.z() ), 0 );
        }
    }
    for( int y = ctx.start.y(); y + 8 <= ctx.end.y(); ++y ) {
        for( int x = ctx.start.x(); x <= ctx.end.x(); ++x ) {
            push_candidate( tripoint_abs_ms( x, y, ctx.start.z() ),
                            tripoint_abs_ms( x, y + 8, ctx.start.z() ), 1 );
        }
    }
    for( int y = ctx.start.y(); y + 2 <= ctx.end.y(); ++y ) {
        for( int x = ctx.start.x(); x + 2 <= ctx.end.x(); ++x ) {
            push_candidate( tripoint_abs_ms( x, y, ctx.start.z() ),
                            tripoint_abs_ms( x + 2, y + 2, ctx.start.z() ), 2 );
        }
    }

    if( candidates.empty() ) {
        return std::nullopt;
    }
    std::sort( candidates.begin(), candidates.end(),
    []( const candidate_rect & lhs, const candidate_rect & rhs ) {
        if( lhs.anchor_dist != rhs.anchor_dist ) {
            return lhs.anchor_dist > rhs.anchor_dist;
        }
        if( lhs.shape_order != rhs.shape_order ) {
            return lhs.shape_order < rhs.shape_order;
        }
        if( lhs.start.y() != rhs.start.y() ) {
            return lhs.start.y() > rhs.start.y();
        }
        return lhs.start.x() < rhs.start.x();
    } );
    return std::make_pair( candidates.front().start, candidates.front().end );
}

std::optional<tripoint_abs_ms> smart_zone_pick_outside_rotten( const smart_zone_plan_context &ctx )
{
    constexpr int max_search_radius = 6;
    for( int radius = 1; radius <= max_search_radius; ++radius ) {
        std::vector<tripoint_abs_ms> candidates;
        for( int x = ctx.start.x() - radius; x <= ctx.end.x() + radius; ++x ) {
            candidates.emplace_back( x, ctx.start.y() - radius, ctx.start.z() );
        }
        for( int y = ctx.start.y() - radius + 1; y <= ctx.end.y() + radius; ++y ) {
            candidates.emplace_back( ctx.end.x() + radius, y, ctx.start.z() );
        }
        for( int x = ctx.end.x() + radius - 1; x >= ctx.start.x() - radius; --x ) {
            candidates.emplace_back( x, ctx.end.y() + radius, ctx.start.z() );
        }
        for( int y = ctx.end.y() + radius - 1; y > ctx.start.y() - radius; --y ) {
            candidates.emplace_back( ctx.start.x() - radius, y, ctx.start.z() );
        }
        for( const tripoint_abs_ms &p : candidates ) {
            if( !ctx.here.inbounds( p ) ) {
                continue;
            }
            const tripoint_bub_ms local = ctx.here.get_bub( p );
            if( !ctx.here.is_outside( local ) || ctx.here.impassable( local ) ) {
                continue;
            }
            if( smart_zone_has_non_storage_zone_at( ctx.mgr, ctx.fac, p ) ) {
                continue;
            }
            return p;
        }
    }
    return std::nullopt;
}

std::vector<tripoint_abs_ms> smart_zone_beds_inside( const smart_zone_plan_context &ctx )
{
    std::vector<tripoint_abs_ms> beds;
    for( const tripoint_abs_ms &p : smart_zone_sorted_points( ctx ) ) {
        const std::string id = smart_zone_tile_id( ctx.here, p );
        if( smart_zone_id_has_any( id, { "bed", "cot", "mattress", "bunk" } ) ) {
            beds.push_back( p );
        }
    }
    return beds;
}
}

basecamp_smart_zone_result auto_place_basecamp_smart_zones(
    const tripoint_abs_ms &start, const tripoint_abs_ms &end,
    const faction_id &fac, map *pmap )
{
    map &here = pmap == nullptr ? get_map() : *pmap;
    zone_manager &mgr = zone_manager::get_manager();
    const tripoint_abs_ms start_point = std::min( start, end );
    const tripoint_abs_ms end_point = std::max( start, end );
    smart_zone_plan_context ctx {
        here,
        mgr,
        fac,
        start_point,
        end_point,
        tripoint_abs_ms( ( start_point.x() + end_point.x() ) / 2,
                         ( start_point.y() + end_point.y() ) / 2,
                         start_point.z() ),
        {},
        {},
        {}
    };

    const auto pick_fire_anchor = [&]( const tripoint_abs_ms & p ) {
        const tripoint_bub_ms local = here.get_bub( p );
        const std::string id = smart_zone_tile_id( here, p );
        const int rank = here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_FIRE_CONTAINER, local ) ||
                         here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_USABLE_FIRE, local ) ? 0 :
                         smart_zone_id_has_any( id, { "brazier", "fireplace", "woodstove", "firepit" } ) ? 1 : 10;
        return std::make_tuple( rank, smart_zone_manhattan_dist( ctx.center, p ), p.y(), p.x() );
    };
    const auto pick_food_anchor = [&]( const tripoint_abs_ms & p ) {
        const tripoint_bub_ms local = here.get_bub( p );
        const std::string id = smart_zone_tile_id( here, p );
        const int rank = here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_NO_SPOIL, local ) ? 0 :
                         smart_zone_id_has_any( id, { "fridge", "freezer", "refrigerator", "cooler" } ) ? 1 : 10;
        return std::make_tuple( rank, smart_zone_manhattan_dist( ctx.center, p ), p.y(), p.x() );
    };
    const auto pick_equipment_anchor = [&]( const tripoint_abs_ms & p ) {
        const tripoint_bub_ms local = here.get_bub( p );
        const std::string id = smart_zone_tile_id( here, p );
        const int rank = here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_FLAT_SURF, local ) ? 0 :
                         smart_zone_id_has_any( id, { "table", "counter", "workbench", "desk" } ) ? 1 : 10;
        return std::make_tuple( rank, smart_zone_manhattan_dist( ctx.center, p ), p.y(), p.x() );
    };
    const auto pick_clothing_anchor = [&]( const tripoint_abs_ms & p ) {
        const tripoint_bub_ms local = here.get_bub( p );
        const std::string id = smart_zone_tile_id( here, p );
        const int rank = smart_zone_id_has_any( id, { "dresser", "wardrobe", "cupboard", "closet", "locker", "cabinet" } )
                         ? 0 :
                         here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_CONTAINER, local ) ? 1 :
                         here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_CAN_SIT, local ) ? 2 : 10;
        return std::make_tuple( rank, smart_zone_manhattan_dist( ctx.center, p ), p.y(), p.x() );
    };

    const std::optional<tripoint_abs_ms> fire_anchor = smart_zone_pick_point( ctx, pick_fire_anchor );
    if( !fire_anchor ) {
        return { false, _( "Smart zoning could not find a usable crafting anchor inside the Basecamp inventory zone." ), 0 };
    }
    smart_zone_reserve_tile( ctx, *fire_anchor );
    ctx.main_anchors.push_back( *fire_anchor );

    const std::optional<tripoint_abs_ms> splintered_tile = smart_zone_pick_adjacent( ctx,
            *fire_anchor );
    if( !splintered_tile ) {
        return { false, _( "Basecamp inventory zone is too small for Smart Zone Manager v1." ), 0 };
    }
    smart_zone_reserve_tile( ctx, *splintered_tile );

    const auto pick_and_reserve_near = [&]( const tripoint_abs_ms & origin, const int min_dist ) {
        const std::optional<tripoint_abs_ms> picked = smart_zone_pick_near( ctx, origin, min_dist );
        if( picked ) {
            smart_zone_reserve_tile( ctx, *picked );
        }
        return picked;
    };

    const std::optional<tripoint_abs_ms> food_anchor = smart_zone_pick_point( ctx, pick_food_anchor );
    if( !food_anchor ) {
        return { false, _( "Basecamp inventory zone is too small for Smart Zone Manager v1." ), 0 };
    }
    smart_zone_reserve_tile( ctx, *food_anchor );
    ctx.main_anchors.push_back( *food_anchor );
    const std::optional<tripoint_abs_ms> drink_tile = pick_and_reserve_near( *food_anchor, 1 );
    if( !drink_tile ) {
        return { false, _( "Basecamp inventory zone is too small for Smart Zone Manager v1." ), 0 };
    }

    const std::optional<tripoint_abs_ms> equipment_anchor = smart_zone_pick_point( ctx,
            pick_equipment_anchor );
    if( !equipment_anchor ) {
        return { false, _( "Basecamp inventory zone is too small for Smart Zone Manager v1." ), 0 };
    }
    smart_zone_reserve_tile( ctx, *equipment_anchor );
    ctx.main_anchors.push_back( *equipment_anchor );
    const std::optional<tripoint_abs_ms> ammo_tile = pick_and_reserve_near( *equipment_anchor, 1 );
    if( !ammo_tile ) {
        return { false, _( "Basecamp inventory zone is too small for Smart Zone Manager v1." ), 0 };
    }

    const std::optional<tripoint_abs_ms> clothing_anchor = smart_zone_pick_point( ctx,
            pick_clothing_anchor );
    if( !clothing_anchor ) {
        return { false, _( "Basecamp inventory zone is too small for Smart Zone Manager v1." ), 0 };
    }
    smart_zone_reserve_tile( ctx, *clothing_anchor );
    ctx.main_anchors.push_back( *clothing_anchor );
    const std::optional<tripoint_abs_ms> dirty_tile = pick_and_reserve_near( *clothing_anchor, 1 );
    if( !dirty_tile ) {
        return { false, _( "Basecamp inventory zone is too small for Smart Zone Manager v1." ), 0 };
    }

    const std::optional<tripoint_abs_ms> wood_tile = pick_and_reserve_near( *fire_anchor, 1 );
    const std::optional<tripoint_abs_ms> tools_tile = wood_tile ?
            pick_and_reserve_near( *fire_anchor, 1 ) : std::nullopt;
    const std::optional<tripoint_abs_ms> parts_tile = tools_tile ?
            pick_and_reserve_near( *fire_anchor, 1 ) : std::nullopt;
    const std::optional<tripoint_abs_ms> books_tile = parts_tile ?
            pick_and_reserve_near( *fire_anchor, 1 ) : std::nullopt;
    const std::optional<tripoint_abs_ms> containers_tile = books_tile ?
            pick_and_reserve_near( *fire_anchor, 1 ) : std::nullopt;
    const std::optional<tripoint_abs_ms> magazines_tile = containers_tile ?
            pick_and_reserve_near( *fire_anchor, 1 ) : std::nullopt;
    const std::optional<tripoint_abs_ms> chemical_tile = magazines_tile ?
            pick_and_reserve_near( *fire_anchor, 2 ) : std::nullopt;
    const std::optional<tripoint_abs_ms> drugs_tile = chemical_tile ?
            pick_and_reserve_near( *fire_anchor, 2 ) : std::nullopt;
    if( !wood_tile || !tools_tile || !parts_tile || !books_tile || !containers_tile ||
        !magazines_tile || !chemical_tile || !drugs_tile ) {
        return { false, _( "Basecamp inventory zone is too small for Smart Zone Manager v1." ), 0 };
    }

    const std::vector<tripoint_abs_ms> beds = smart_zone_beds_inside( ctx );
    for( const tripoint_abs_ms &bed : beds ) {
        if( smart_zone_has_non_storage_zone_at( ctx.mgr, ctx.fac, bed ) ) {
            return { false, _( "Smart zoning would overwrite existing non-basecamp zones, so it was cancelled." ), 0 };
        }
        smart_zone_reserve_tile( ctx, bed );
    }

    const auto unsorted_rect = smart_zone_pick_unsorted_rect( ctx );
    if( !unsorted_rect ) {
        return { false, _( "Basecamp inventory zone is too small for Smart Zone Manager v1." ), 0 };
    }
    smart_zone_reserve_rect( ctx, unsorted_rect->first, unsorted_rect->second );

    const std::optional<tripoint_abs_ms> rotten_tile = smart_zone_pick_outside_rotten( ctx );
    if( !rotten_tile ) {
        return { false, _( "Smart zoning could not find a clean outside tile for the rotten dump zone." ), 0 };
    }

    smart_zone_plan_single( ctx, zone_type_SOURCE_FIREWOOD, *fire_anchor,
                            _( "Smartzone fire source" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_CUSTOM, *splintered_tile,
                            _( "Smartzone splintered wood" ), "splintered" );
    smart_zone_plan_single( ctx, zone_type_SOURCE_FIREWOOD, *splintered_tile,
                            _( "Smartzone kindling" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_WOOD, *wood_tile,
                            _( "Smartzone wood" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_TOOLS, *tools_tile,
                            _( "Smartzone tools" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_SPARE_PARTS, *parts_tile,
                            _( "Smartzone spare parts" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_BOOKS, *books_tile,
                            _( "Smartzone books" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_MANUALS, *books_tile,
                            _( "Smartzone manuals" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_CONTAINERS, *containers_tile,
                            _( "Smartzone containers" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_MAGAZINES, *magazines_tile,
                            _( "Smartzone weapon magazines" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_CHEMICAL, *chemical_tile,
                            _( "Smartzone chemicals" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_DRUGS, *drugs_tile,
                            _( "Smartzone drugs" ) );

    smart_zone_plan_single( ctx, zone_type_LOOT_FOOD, *food_anchor,
                            _( "Smartzone food" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_DRINK, *drink_tile,
                            _( "Smartzone drinks" ) );

    smart_zone_plan_single( ctx, zone_type_LOOT_GUNS, *equipment_anchor,
                            _( "Smartzone guns" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_AMMO, *ammo_tile,
                            _( "Smartzone ammo" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_MAGAZINES, *ammo_tile,
                            _( "Smartzone weapon magazines" ) );

    smart_zone_plan_single( ctx, zone_type_LOOT_CLOTHING, *clothing_anchor,
                            _( "Smartzone clothing" ) );
    smart_zone_plan_single( ctx, zone_type_LOOT_CUSTOM, *dirty_tile,
                            _( "Smartzone dirty clothing" ), "dirty" );
    smart_zone_plan_single( ctx, zone_type_LOOT_CUSTOM, *rotten_tile,
                            _( "Smartzone rotten dump" ), "rotten" );
    smart_zone_plan_rect( ctx, zone_type_LOOT_UNSORTED,
                          unsorted_rect->first, unsorted_rect->second,
                          _( "Smartzone unsorted" ) );
    smart_zone_plan_rect( ctx, zone_type_AUTO_EAT,
                          ctx.start, ctx.end,
                          _( "Smartzone auto eat" ) );
    smart_zone_plan_rect( ctx, zone_type_AUTO_DRINK,
                          ctx.start, ctx.end,
                          _( "Smartzone auto drink" ) );

    for( const tripoint_abs_ms &bed : beds ) {
        smart_zone_plan_single( ctx, zone_type_LOOT_CUSTOM, bed,
                                _( "Smartzone blankets" ), "blanket" );
        smart_zone_plan_single( ctx, zone_type_LOOT_CUSTOM, bed,
                                _( "Smartzone quilts" ), "quilt" );
    }

    for( const smart_zone_plan_entry &entry : ctx.planned ) {
        mapgen_place_zone( entry.start, entry.end, entry.type, ctx.fac,
                           entry.name, entry.filter, &ctx.here );
    }
    return { true, _( "Smart Zone Manager v1 placed the Smartzone helper layout." ),
             static_cast<int>( ctx.planned.size() ) };
}

std::unique_ptr<talker> get_talker_for( zone_data &me )
{
    return std::make_unique<talker_zone>( &me );
}

std::unique_ptr<const_talker> get_talker_for( const zone_data &me )
{
    return std::make_unique<talker_zone_const>( &me );
}

std::unique_ptr<talker> get_talker_for( zone_data *me )
{
    return std::make_unique<talker_zone>( me );
}
