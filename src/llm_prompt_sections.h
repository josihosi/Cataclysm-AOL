#pragma once
#ifndef CATA_SRC_LLM_PROMPT_SECTIONS_H
#define CATA_SRC_LLM_PROMPT_SECTIONS_H

#include <array>
#include <cstddef>
#include <string>

#include "translations.h"

namespace llm_prompt
{
enum class conversation : size_t { follower, ambient, radio, in_person };
struct column {
    conversation kind;
    const char *id;
    const char *label;
    const char *description;
};

inline constexpr std::array<column, 4> columns = {{
        {
            conversation::follower, "FOLLOWER", translate_marker( "Follower" ),
            translate_marker( "Spoken commands to allies and spontaneous follower check-ins." )
        },
        {
            conversation::ambient, "AMBIENT", translate_marker( "Ambient" ),
            translate_marker( "A bystander's speech-only reply to an overheard line." )
        },
        {
            conversation::radio, "RADIO", translate_marker( "Radio" ),
            translate_marker( "Human radio contacts, including shared channels." )
        },
        {
            conversation::in_person, "IN_PERSON", translate_marker( "In person" ),
            translate_marker( "Typed face-to-face chat, including social and tense encounters." )
        }
    }
};

enum class cell { unavailable, fixed, optional };
struct section {
    const char *id;
    const char *label;
    const char *description;
    std::array<cell, columns.size()> cells;

    cell policy( conversation kind ) const {
        return cells[static_cast<size_t>( kind )];
    }
    std::string option( conversation kind ) const {
        return std::string( "LLM_PROMPT_" ) + columns[static_cast<size_t>( kind )].id + "_" + id;
    }
    bool enabled( conversation kind ) const;
};

// In column order. Only optional cells have settings. A section can still be
// empty on a particular turn, e.g. a character with no background summary.
inline constexpr section identity{
    "IDENTITY", translate_marker( "Speaker and situation" ),
    translate_marker( "Speaker, role and encounter, including radio channel and known caller when applicable." ),
    { cell::fixed, cell::fixed, cell::fixed, cell::fixed }
};
inline constexpr section latest{
    "LATEST", translate_marker( "Current message" ),
    translate_marker( "The latest line or the cue to speak when there is no direct input." ),
    { cell::fixed, cell::fixed, cell::fixed, cell::fixed }
};
inline constexpr section voice{
    "VOICE", translate_marker( "Tone and expression" ),
    translate_marker( "Short background summary and sample expression when available." ),
    { cell::optional, cell::optional, cell::optional, cell::unavailable }
};
inline constexpr section actor_card{
    "ACTOR_CARD", translate_marker( "Actor card" ),
    translate_marker( "Full character background.  Private cards are only eligible for local dialogue." ),
    { cell::unavailable, cell::unavailable, cell::unavailable, cell::optional }
};
inline constexpr section follow_mode{
    "FOLLOW_MODE", translate_marker( "Follow mode" ),
    translate_marker( "Current follow or hold mode.  Follower command instructions refer to this field." ),
    { cell::fixed, cell::optional, cell::unavailable, cell::unavailable }
};
inline constexpr section condition{
    "CONDITION", translate_marker( "Physical condition" ),
    translate_marker( "Morale, needs, pain, stamina, health and active effects." ),
    { cell::optional, cell::optional, cell::optional, cell::optional }
};
inline constexpr section emotions{
    "EMOTIONS", translate_marker( "Emotions" ),
    translate_marker( "Perceived danger, panic and confidence." ),
    { cell::optional, cell::optional, cell::optional, cell::optional }
};
inline constexpr section personality{
    "PERSONALITY", translate_marker( "Personality" ),
    translate_marker( "Aggression, bravery, collecting and altruism." ),
    { cell::optional, cell::optional, cell::optional, cell::optional }
};
inline constexpr section opinion{
    "OPINION", translate_marker( "Opinion of player" ),
    translate_marker( "Trust, intimidation, respect and anger." ),
    { cell::optional, cell::optional, cell::optional, cell::optional }
};
inline constexpr section nearby{
    "NEARBY", translate_marker( "Threats and friendlies" ),
    translate_marker( "Nearby creature lists.  Maps have their own creature legends." ),
    { cell::optional, cell::optional, cell::unavailable, cell::unavailable }
};
inline constexpr section equipment{
    "EQUIPMENT", translate_marker( "Equipment and supplies" ),
    translate_marker( "Wielded item, weapons and bandaging.  In person, only the base item name, bandaging and whether the player is armed." ),
    { cell::optional, cell::optional, cell::optional, cell::optional }
};
inline constexpr section inventory{
    "INVENTORY", translate_marker( "Carried inventory" ),
    translate_marker( "Radio speaker's grouped pack contents.  Follower inventory selection is a separate call." ),
    { cell::unavailable, cell::unavailable, cell::optional, cell::unavailable }
};
inline constexpr section weather{
    "WEATHER", translate_marker( "Season and weather" ),
    translate_marker( "Season and weather at the speaker's location, plus time in person." ),
    { cell::unavailable, cell::unavailable, cell::optional, cell::optional }
};
inline constexpr section local_map{
    "LOCAL_MAP", translate_marker( "Local map and legend" ),
    translate_marker( "Grid, axes and creature letters stay together.  Follower movement and target commands require them." ),
    { cell::fixed, cell::optional, cell::unavailable, cell::optional }
};
inline constexpr section overmap{
    "OVERMAP", translate_marker( "Familiar overmap" ),
    translate_marker( "Regional map with landmarks and directions.  Radio meeting offers require this same map." ),
    { cell::unavailable, cell::unavailable, cell::fixed, cell::optional }
};
inline constexpr section commitments{
    "COMMITMENTS", translate_marker( "Meetings and quests" ),
    translate_marker( "Radio agreements and outstanding offers, or the current encounter's quest facts and restrictions." ),
    { cell::unavailable, cell::unavailable, cell::fixed, cell::fixed }
};
inline constexpr section history{
    "HISTORY", translate_marker( "Conversation history" ),
    translate_marker( "Earlier and overheard dialogue, remembered events and recaps.  Off skips recap calls and keeps saved memories." ),
    { cell::optional, cell::optional, cell::optional, cell::optional }
};
inline constexpr section acting{
    "ACTING", translate_marker( "Acting and reply format" ),
    translate_marker( "Acting directions, private radio role, output rules and examples as supplied by the prompt." ),
    { cell::fixed, cell::fixed, cell::fixed, cell::fixed }
};
inline constexpr section actions{
    "ACTIONS", translate_marker( "Allowed actions" ),
    translate_marker( "Follower commands, radio meeting trigger or the intents available in this encounter.  Ambient replies are speech only." ),
    { cell::fixed, cell::unavailable, cell::fixed, cell::fixed }
};

inline constexpr const section *sections[] = {
    &identity, &latest, &voice, &actor_card, &follow_mode, &condition, &emotions, &personality,
    &opinion, &nearby, &equipment, &inventory, &weather, &local_map, &overmap, &commitments,
    &history, &acting, &actions
};

// Readable prompt only, after memory compaction. Never runner configuration.
std::string last_rendered( conversation kind );
void clear_previews();
} // namespace llm_prompt

#endif // CATA_SRC_LLM_PROMPT_SECTIONS_H
