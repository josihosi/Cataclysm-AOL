#pragma once
#ifndef CATA_SRC_NPC_CHAT_H
#define CATA_SRC_NPC_CHAT_H

#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dialogue.h"
#include "radio_memory.h"

class npc;
class dialogue_imgui_impl;

namespace npc_chat
{
using messages = std::vector<std::pair<std::string, std::string>>;

struct reply {
    std::string text;
    std::optional<radio_memory::update> recap;
};

// The runner owns no game objects. A discarded future cannot dispatch a tool.
struct stream {
    std::atomic<bool> cancelled{ false };
    // Checked on the game thread, including after a modal or a provider change.
    std::function<bool()> current;
    std::string conversation;
    // The game thread binds narration to one mission before inference.
    int offer_id = -1;
    std::mutex mutex;
    std::string speech;
    std::future<reply> result;
};

bool local_backend( const std::string &backend, const std::string &url, const std::string &model );
bool available();
std::string interaction_instructions( dialogue &d, const talk_topic &topic,
                                      const std::string &line, bool local );
std::shared_ptr<stream> request( dialogue &d, const talk_topic &topic,
                                 const std::string &opening, const std::string &line, int pending = -1 );
std::string situation( npc &who, const std::string &card, const std::string &scene );
std::string readable_prompt( const messages &turns, const std::string &player,
                             const std::string &actor );

enum class route { native, social, stranger, tense, negotiation };
route select_route( const npc &who, const std::string &topic );
bool random_actor( const npc &who );
const std::string &portrait( const npc &who );
// Unqualified legacy histories (including native dialogue) stay private.
std::string memory_key( const npc &who, bool local = true );
std::string local_actor_card( dialogue &d );
std::string original_card( character_id actor );

struct choice {
    std::string intent;
    talk_response response;
    std::string source;
};
std::vector<choice> choices( dialogue &d, const talk_topic &topic, int pending = -1 );
int offered_job( const std::vector<choice> &allowed );
messages prompt_for( npc &who, const talk_topic &topic, const std::string &opening,
                     const std::vector<choice> &allowed, const std::string &card,
                     const radio_memory::context &memory, const std::string &line, bool local,
                     int pending = -1 );

struct answer {
    std::string speech;
    std::string intent;
    std::string reaction;
    std::string evidence;
};
answer interpret( const std::string &line, const std::string &output,
                  const std::vector<choice> &allowed );
std::string react( npc &who, const std::string &line, const answer &proposal );
mission *offer( const npc &who, int pending = -1 );
bool accept( dialogue &d, int pending );
void remember_event( const npc &who, const std::string &fact );

struct panel {
    std::vector<std::pair<std::string, std::string>> buttons;
    std::string action;
    std::string review;
    std::string confirm_label;
    bool offline = false;
    std::string draft;
    std::string partial;
    std::string hint;
    bool focus = true;
    bool submitted = false;
    bool leave = false;
    bool waiting = false;
    bool accepting = false;
    bool can_accept = false;
    int revision = 0;
    void draw();
};

std::optional<talk_topic> converse( dialogue &d, dialogue_imgui_impl &window,
                                    const talk_topic &topic, const std::string &opening );
} // namespace npc_chat
#endif
