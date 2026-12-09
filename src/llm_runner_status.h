#pragma once
#ifndef CATA_SRC_LLM_RUNNER_STATUS_H
#define CATA_SRC_LLM_RUNNER_STATUS_H

#include <optional>
#include <string>
#include <vector>

namespace llm_intent
{
enum class runner_check_state { unchecked, checking, ready, failed };
struct runner_check_status {
    runner_check_state state = runner_check_state::unchecked;
    std::string detail;
};

enum class chatgpt_setup_action { sign_in, list_models, sign_out };
struct chatgpt_model {
    std::string slug;
    std::string display_name;
};
struct chatgpt_setup_result {
    chatgpt_setup_action action;
    bool ok = false;
    std::string detail;
    std::vector<chatgpt_model> models;
    std::string selected;
    std::string account_label;
};

bool begin_chatgpt_setup( chatgpt_setup_action action );
bool chatgpt_setup_busy();
void cancel_chatgpt_setup();
std::optional<chatgpt_setup_result> poll_chatgpt_setup();

void invalidate_runner_check();
void check_runner( bool retry = false );
runner_check_status current_runner_status();
bool enabled();
} // namespace llm_intent

void open_llm_settings();

#endif // CATA_SRC_LLM_RUNNER_STATUS_H
