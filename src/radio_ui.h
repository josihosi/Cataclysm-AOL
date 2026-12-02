#pragma once
#ifndef CATA_SRC_RADIO_UI_H
#define CATA_SRC_RADIO_UI_H

#include <optional>

#include "coordinates.h"

class Character;
class item;

namespace radio_ui
{
std::optional<int> scan_channels( Character *p, item *it, const tripoint_bub_ms &pos );
void scan_channels( Character &player );
void browse_overmap();
} // namespace radio_ui

#endif // CATA_SRC_RADIO_UI_H
