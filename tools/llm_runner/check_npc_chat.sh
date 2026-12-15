#!/bin/bash
# Mac tiles handoff. Pass the test binary as the first argument when using another build.
# No live accounts, network transports or personal saves are used.
set -eu
cd "$(dirname "$0")/../.."
binary=${1:-tests/.build/chat/cata_test}
if [[ ! -x "$binary" ]]; then
    echo "Pass the path to the Mac tiles cata_test executable." >&2
    exit 1
fi
export SDL_VIDEODRIVER=dummy PYTHONDONTWRITEBYTECODE=1
ulimit -c 0
scratch=$(mktemp -d "${TMPDIR:-/tmp}/caol-chat.XXXXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
# Each game fixture needs its own process and newly initialized world.
for tag in npc_chat npc_chat_providers llm_prompt llm_prompt_reload llm_prompt_providers \
    npc_chat_ui npc_chat_handoff npc_chat_camp_inquiry npc_chat_controls npc_chat_consent \
    npc_chat_objective npc_chat_stale_offer npc_chat_routes npc_chat_branches \
    npc_chat_trials npc_chat_tense_ui npc_chat_promise_ui npc_chat_joint_ui npc_promises speech_memory; do
    echo "Checking [$tag] with synthetic providers"
    "$binary" --user-dir "$scratch/$tag/" --drop-world --rng-seed 4721 "[$tag]"
done
cd tools/llm_runner
python3 -B -m unittest \
    test_runner.RunnerFinalResponseTest.test_local_dialogue_preview_is_speech_only_and_requires_normal_stop \
    test_runner.RunnerFinalResponseTest.test_nonstreamed_dialogue_requires_complete_text_and_no_provider_tools \
    test_chatgpt_backend.ChatGPTPlanTest.test_inference_preserves_turns_and_never_uses_unfinished_output
