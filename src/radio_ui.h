#pragma once
#ifndef CATA_SRC_RADIO_UI_H
#define CATA_SRC_RADIO_UI_H

#include <functional>
#include <optional>
#include <string>

#include "coordinates.h"

class Character;
class item_location;
class npc;

namespace radio_ui
{
std::optional<int> scan_channels( Character *p, item_location &it, const tripoint_bub_ms &pos );
void scan_channels( Character &player );
void browse_overmap();
void check_in( const std::string &name, const std::function<npc *()> &reachable );
} // namespace radio_ui

#endif // CATA_SRC_RADIO_UI_H
