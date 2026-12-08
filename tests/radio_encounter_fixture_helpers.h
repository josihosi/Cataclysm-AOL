#pragma once

#include <sstream>
#include <string>
#include <utility>

#include "cata_catch.h"
#include "clzones.h"
#include "json.h"
#include "json_loader.h"
#include "mission.h"
#include "radio_memory.h"

class restore_radio_fixture_zones
{
    public:
        restore_radio_fixture_zones() : saved( zone_manager::get_manager() ) {}
        ~restore_radio_fixture_zones() {
            zone_manager::get_manager() = std::move( saved );
        }
    private:
        zone_manager saved;
};

class restore_radio_fixture_memory
{
    public:
        restore_radio_fixture_memory() {
            std::ostringstream data;
            JsonOut json( data );
            radio_memory::serialize( json );
            saved = data.str();
        }
        ~restore_radio_fixture_memory() {
            radio_memory::deserialize( json_loader::from_string( saved ) );
        }
    private:
        std::string saved;
};

// remove_active_world_mission only removes in-progress entries. Restore that
// state solely for teardown, after the player has released this fixture mission.
inline void remove_radio_fixture_mission( mission *quest )
{
    if( !quest ) {
        return;
    }
    const int uid = quest->get_id();
    if( !quest->in_progress() ) {
        quest->deserialize( json_loader::from_string(
                                R"({"type_id":"MISSION_RADIO_MEETING","status":"in_progress","target":[0,0,0]})" ).get_object() );
    }
    quest->remove_active_world_mission( *quest );
    CHECK( mission::find( uid, true ) == nullptr );
}
