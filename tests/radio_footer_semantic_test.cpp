#include "cata_catch.h"
#include "semantic_surface.h"

TEST_CASE( "warned radio footer action remains frame bound and single use",
           "[semantic_surface][radio_footer]" )
{
    semantic_surface_manager manager( "radio-footer-test" );
    int calls = 0;
    semantic_surface_scope chat( manager, "radio_chat", "Radio", { { "draft_ready", "false" } }, {
        { "radio_chat.transmit_again", "", "Transmit again", false }
    }, [&calls]( const semantic_action_request & ) {
        ++calls;
        return semantic_action_dispatch_result{ true, "", "", false, false };
    } );
    const auto empty = *manager.top();
    REQUIRE( manager.submit_request( { manager.run_id(), empty.surface_id, empty.frame_id,
                                       "empty", "radio_chat.transmit_again", std::nullopt, {} } ) );
    CHECK_FALSE( chat.consume_request() );
    CHECK( calls == 0 );
    REQUIRE( chat.publish( { { "draft_ready", "true" } }, {
        { "radio_chat.transmit_again", "", "Transmit again", true }
    } ) );
    const auto ready = *manager.top();
    REQUIRE( ready.frame_id != empty.frame_id );
    REQUIRE( manager.submit_request( { manager.run_id(), ready.surface_id, empty.frame_id,
                                       "stale", "radio_chat.transmit_again", std::nullopt, {} } ) );
    CHECK_FALSE( chat.consume_request() );
    CHECK( calls == 0 );
    const semantic_action_request action{ manager.run_id(), ready.surface_id, ready.frame_id,
                                         "once", "radio_chat.transmit_again", std::nullopt, {} };
    REQUIRE( manager.submit_request( action ) );
    REQUIRE( chat.consume_request() );
    CHECK( calls == 1 );
    CHECK_FALSE( manager.submit_request( action ) );
    CHECK_FALSE( chat.consume_request() );
    CHECK( calls == 1 );
}
