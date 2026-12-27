// Reuse bubble_radio's real mission, verified roster, native turns and teardown.
// This shorter check ends after physical local travel, before the final posts.
namespace
{
template<typename Advance>
void lab_radio_trip( const bubble_radio_frame &now, const Advance &advance, int cadence,
                     const std::string &site, int mission )
{
    const auto start = now;
    std::string ids;
    for( const auto &a : start.actors ) {
        const auto who = overmap_buffer.find_npc( a.id );
        REQUIRE( who );
        REQUIRE( who->get_fac_id() == faction_id( "cannibal_camp" ) );
        REQUIRE_FALSE( a.inbounds );
        REQUIRE_FALSE( a.local );
        ids += ( ids.empty() ? "" : "," ) + std::to_string( a.id.get_value() );
    }
    const npc_lab_trace trace( ids );
    std::ostringstream stream;
    JsonOut out( stream );
    out.start_object();
    out.member( "scenario", "overmap" );
    out.member( "seed", Catch::rngSeed() );
    out.member( "start_turn", start.turn );
    out.member( "cadence", cadence );
    out.member( "site", site );
    out.member( "mission", mission );
    out.member( "faction", "cannibal_camp" );
    out.member( "player_ms", start.player );
    out.member( "origin_sm", start.origin );
    out.member( "steps" );
    out.start_array();
    std::set<character_id> remote, entered, acted, walked;
    int party_steps = 0;
    std::set<std::string> failures;
    std::cout << "NPC_LAB_STAGE overmap" << std::endl;
    // The test world's new-game pass can run the scheduler without advancing
    // time. Keep that pass out of both the evidence and the elapsed turn count.
    if( g->new_game ) {
        advance();
        REQUIRE( now.turn == start.turn );
    }
    while( now.turn - start.turn < 6 * cadence ) {
        const auto before = now;
        if( trace.enabled && before.turn == start.turn ) {
            // The first advancing turn is due. Retain the native stage call
            // count on just that turn, without collecting a timing campaign.
            override_option diagnostic( "RAID_PERFORMANCE_DIAGNOSTIC", "quiet_signal" );
            advance();
        } else {
            advance();
        }
        REQUIRE( now.turn == before.turn + 1 );
        REQUIRE( now.origin == start.origin );
        const bool due = calendar::once_every( time_between_npc_OM_moves );
        bool all_remote = true;
        for( size_t i = 0; i < now.actors.size(); ++i ) {
            const auto &a = before.actors[i];
            const auto &b = now.actors[i];
            REQUIRE( b.id == start.actors[i].id );
            const auto from = project_to<coords::omt>( a.pos );
            const auto to = project_to<coords::omt>( b.pos );
            const int decisions = b.decisions - a.decisions;
            if( !a.local ) {
                REQUIRE( decisions == 0 );
                REQUIRE( ( due || ( a.pos == b.pos && !b.local ) ) );
            }
            if( b.local ) {
                const auto *local = get_creature_tracker().creature_at<npc>( get_map().get_bub( b.pos ) );
                REQUIRE( local == overmap_buffer.find_npc( b.id ).get() );
            }
            // An OMT change entirely outside the active map proves travel.
            // Admission itself and the first local step are independent events.
            const bool coarse = due && !a.local && !b.local && from != to;
            all_remote &= coarse;
            if( coarse ) {
                REQUIRE( square_dist( from, to ) == 1 );
                remote.insert( b.id );
            }
            const bool crossing = !a.local && b.local;
            if( crossing ) {
                entered.insert( b.id );
            }
            const bool local_turn = a.local && b.local && decisions > 0;
            const bool first = local_turn && acted.insert( b.id ).second;
            const bool step = local_turn && !due && a.pos != b.pos && walked.insert( b.id ).second;
            if( !due && !crossing && !first && !step && a.local == b.local ) {
                continue;
            }
            out.start_object();
            out.member( "turn", now.turn );
            out.member( "id", b.id.get_value() );
            out.member( "due", due );
            out.member( "from_omt", from );
            out.member( "to_omt", to );
            out.member( "before_ms", a.pos );
            out.member( "after_ms", b.pos );
            out.member( "target_omt", b.target );
            out.member( "owner_before", a.local ? "local" : "overmap" );
            out.member( "owner_after", b.local ? "local" : "overmap" );
            out.member( "route_before", a.route.size() );
            out.member( "route_after", b.route.size() );
            out.member( "stored", b.stored );
            out.member( "local_before", a.local );
            out.member( "local_after", b.local );
            out.member( "inbounds_before", a.inbounds );
            out.member( "inbounds_after", b.inbounds );
            out.member( "decisions", decisions );
            out.member( "first_action", first );
            out.member( "first_move", step );
            out.end_object();
        }
        party_steps += all_remote;
        if( acted.size() == start.actors.size() && walked.count( start.actors.front().id ) ) {
            break;
        }
    }
    out.end_array();
    if( !party_steps || remote.size() != start.actors.size() ) {
        failures.insert( "missing offscreen OMT progress" );
    }
    if( entered.size() != start.actors.size() || acted != entered ||
        !walked.count( start.actors.front().id ) ) {
        failures.insert( "incomplete handover or local movement" );
    }
    out.member( "end_turn", now.turn );
    out.member( "offscreen_party_steps", party_steps );
    out.member( "failures", failures );
    out.end_object();
    std::cout << "NPC_LAB_RESULT " << stream.str() << std::endl;
    CAPTURE( failures );
    CHECK( failures.empty() );
}
} // namespace
