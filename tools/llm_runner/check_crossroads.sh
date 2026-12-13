#!/bin/bash
# Explicitly opt into one real provider on the prepared Mac profile.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../.."
case "${1:-}" in
    ollama|api|chatgpt|openvino) export CROSSROADS_LIVE="$1" ;;
    *) echo "Choose one live backend (ollama, api, openvino or chatgpt)." >&2; exit 2 ;;
esac
if [[ ! -x tests/.build/chat/cata_test || ! -d .userdata/npc-chat/save/Crossroads ]]; then
    echo "The prepared Crossroads profile and Mac tiles test build are required." >&2
    exit 1
fi
export SDL_VIDEODRIVER=dummy PYTHONDONTWRITEBYTECODE=1 OPENVINO_TELEMETRY_OPTOUT=1
ulimit -c 0
if [[ ${2:-} == quest ]]; then
    [[ $1 == api ]] || { echo "Use api quest for the public Luna replay." >&2; exit 2; }
    profile=.userdata/npc-chat
    mkdir -p "$profile/experience"
    trial=$(mktemp -d "$profile/experience/quest.XXXXXXXX")
    trap 'rm -rf -- "$trial"' EXIT
    mkdir "$trial/config" "$trial/save" "$trial/screens"
    cp -cR "$profile/save/Crossroads" "$trial/save/"
    cp "$profile/config/luna.json" "$trial/config/options.json"
    export CROSSROADS_QUEST_DIR="$trial/screens"
    tests/.build/chat/cata_test --user-dir "$trial/" --rng-seed 4721 '[live_crossroads]' 2>&1 |
        awk '/^LIVE |^All tests passed|^assertions:|^test cases:/ {print; fflush()} /^LIVE Crossroads quest confirmed/ {ok=1} END {exit !ok}'
    mkdir -p "$profile/experience/quests"
    mv "$trial/screens/"*.png "$profile/experience/quests/"
    exit 0
fi
# Display only test milestones. A local reply or login failure must stay private.
tests/.build/chat/cata_test --user-dir .userdata/npc-chat/ --rng-seed 4721 '[live_crossroads]' 2>&1 |
    awk '/^LIVE |^All tests passed|^assertions:|^test cases:/ {print; fflush()} /^LIVE returned to same conversation/ {ok=1} END {exit !ok}'
