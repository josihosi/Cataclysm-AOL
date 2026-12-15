#pragma once
#ifndef CATA_SRC_NPC_CHAT_TRIALS_H
#define CATA_SRC_NPC_CHAT_TRIALS_H

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dialogue.h"

// In-person dialogue only. The model sees meanings, never dice or private mission state.
namespace npc_chat_trials
{
struct turn;

struct option {
    std::string suffix;
    std::string label;
    std::string key;
    std::shared_ptr<turn> origin;
};

struct review {
    std::string label;
    std::string trial;
    std::string key;
    int chance = 0;
    int modifier = 0;
    bool dangerous = false;
    bool consumed = false;
    std::string outcome;
    option selected;
};

// A valid key still needs the correct topic and an enabled, unique native row.
bool valid_binding( const talk_response &response );
bool supports( const std::string &topic_id );
std::vector<option> options( dialogue &d, const talk_topic &topic );
std::string instructions( const std::vector<option> &allowed );
// Suffix excludes the initial pipe. A proposal is never consent.
std::optional<review> preview( dialogue &d, const talk_topic &topic,
                               const std::vector<option> &allowed, const std::string &suffix );
// All copies of the original offer share one attempt. Recheck after the modal.
std::optional<talk_topic> commit( dialogue &d, const talk_topic &topic, review &attempt );
} // namespace npc_chat_trials

#endif // CATA_SRC_NPC_CHAT_TRIALS_H
