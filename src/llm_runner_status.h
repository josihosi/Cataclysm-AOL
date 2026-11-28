#pragma once
#ifndef CATA_SRC_LLM_RUNNER_STATUS_H
#define CATA_SRC_LLM_RUNNER_STATUS_H

#include <string>

namespace llm_intent
{
enum class runner_check_state { unchecked, checking, ready, failed };
struct runner_check_status {
    runner_check_state state = runner_check_state::unchecked;
    std::string detail;
};

void check_runner( bool retry = false );
runner_check_status current_runner_status();
bool enabled();
} // namespace llm_intent

void open_llm_settings();

#endif // CATA_SRC_LLM_RUNNER_STATUS_H
