#pragma once
#ifndef CATA_SRC_RADIO_FLOOR_H
#define CATA_SRC_RADIO_FLOOR_H

#include <cstddef>
#include <optional>

namespace radio_dialogue
{
// Visit index zero is the player. The caller supplies the currently audible
// humans in stable order and waits for each selected speaker before visiting again.
class floor_cursor
{
    public:
        bool holds() const {
            return player_holds;
        }

        bool lap_ended( std::size_t human_count ) const {
            return next > human_count;
        }

        std::size_t next_slot() const {
            return next;
        }

        void restart_lap() {
            next = 0;
        }

        std::optional<std::size_t> visit( bool speaks ) {
            if( player_holds ) {
                return std::nullopt;
            }
            const std::size_t position = next++;
            player_holds = position == 0 && speaks;
            return speaks ? std::optional<std::size_t>( position ) : std::nullopt;
        }

        void hold() {
            player_holds = true;
        }

        void release() {
            player_holds = false;
        }

    private:
        std::size_t next = 0;
        bool player_holds = false;
};
} // namespace radio_dialogue

#endif // CATA_SRC_RADIO_FLOOR_H
