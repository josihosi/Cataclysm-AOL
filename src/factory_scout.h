#pragma once
#ifndef CATA_SRC_FACTORY_SCOUT_H
#define CATA_SRC_FACTORY_SCOUT_H

namespace bandit_live_world
{
struct site_record;
} // namespace bandit_live_world

namespace factory_scout
{
void observe( const char *event, const bandit_live_world::site_record *only = nullptr );
} // namespace factory_scout

#endif // CATA_SRC_FACTORY_SCOUT_H
