#pragma once
#ifndef CATA_SRC_RADIO_STORM_H
#define CATA_SRC_RADIO_STORM_H

#include <optional>
#include <string>
#include <vector>

#include "coordinates.h"

class avatar;
class Character;

namespace radio_storm
{
struct signal {
    int instance;
    int channel;
};

struct exchange {
    int instance;
    int sequence;
    std::vector<std::string> transmissions;
};

std::optional<signal> audible_signal( const Character &listener, const tripoint_abs_omt &source );
std::optional<exchange> resume( const avatar &player, int channel );
std::optional<exchange> transmit( avatar &player, int channel, int expected_instance,
                                  std::size_t heard_replies, const std::string &text );
std::vector<std::string> reply_at( const exchange &call, std::size_t reply );
std::string warning( std::size_t heard_replies );
void break_contact( avatar &player, int instance );
bool resolve_ending( avatar &player, int instance );
} // namespace radio_storm

#endif // CATA_SRC_RADIO_STORM_H
