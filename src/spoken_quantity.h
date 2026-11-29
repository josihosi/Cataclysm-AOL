#pragma once
#ifndef CATA_SRC_SPOKEN_QUANTITY_H
#define CATA_SRC_SPOKEN_QUANTITY_H

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>

inline int parse_spoken_count_word( std::string_view token )
{
    static constexpr std::array<std::string_view, 10> names = {
        "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"
    };
    const auto match = std::find_if( names.begin(), names.end(), [&]( std::string_view name ) {
        return std::equal( token.begin(), token.end(), name.begin(), name.end(),
        []( unsigned char ch, char lower ) { return std::tolower( ch ) == lower; } );
    } );
    return match == names.end() ? 0 : static_cast<int>( match - names.begin() ) + 1;
}

#endif // CATA_SRC_SPOKEN_QUANTITY_H
