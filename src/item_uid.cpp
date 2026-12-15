#include "item_uid.h"

#include <memory>
#include <ostream>
#include <utility>

#include "game.h"
#include "json.h"

static thread_local bool previewing_items = false;
static thread_local int64_t *private_counter = nullptr;

int64_t generate_next_item_uid()
{
    if( private_counter ) {
        return ( *private_counter )++;
    }
    if( !g ) {
        return 0;
    }
    return g->assign_item_uid();
}

pending_item_uids::pending_item_uids() : first( g ? g->next_item_uid : 0 ), next( first )
{
}

bool pending_item_uids::activate()
{
    if( first == next ) {
        return true;
    }
    if( !g || g->next_item_uid != first ) {
        // A live item was created while choosing cargo. Its ID takes precedence.
        return false;
    }
    g->next_item_uid = next;
    first = next;
    return true;
}

scoped_item_preview::scoped_item_preview() : previous( std::exchange( previewing_items, true ) ),
    previous_counter( private_counter )
{
}

scoped_item_preview::scoped_item_preview( pending_item_uids &ids ) :
    previous( std::exchange( previewing_items, false ) ),
    previous_counter( std::exchange( private_counter, &ids.next ) )
{
}

scoped_item_preview::~scoped_item_preview()
{
    previewing_items = previous;
    private_counter = previous_counter;
}

item_uid item_uid::fresh()
{
    return item_uid( previewing_items ? 0 : generate_next_item_uid() );
}

void item_uid::serialize( JsonOut &jsout ) const
{
    jsout.write( value );
}

void item_uid::deserialize( int64_t i )
{
    value = i;
}

std::ostream &operator<<( std::ostream &o, const item_uid &id )
{
    return o << id.get_value();
}
