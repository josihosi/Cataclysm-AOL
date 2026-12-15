"""Run Windows Tiles conversation checks in isolated worlds without live providers."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[2]
TAGS = (
    "npc_chat", "npc_chat_providers", "llm_prompt", "llm_prompt_reload", "llm_prompt_providers",
    "npc_chat_ui", "npc_chat_handoff",
    "npc_chat_camp_inquiry", "npc_chat_controls", "npc_chat_consent", "npc_chat_objective", "npc_chat_stale_offer",
    "npc_chat_routes", "npc_chat_branches", "npc_chat_trials",
    "npc_chat_tense_ui", "npc_chat_promise_ui", "npc_chat_joint_ui", "npc_promises", "speech_memory",
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("tags", nargs="*")
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               PYTHONDONTWRITEBYTECODE="1")
    if set(args.tags) - set(TAGS):
        parser.error("Choose offline chat tags from " + ", ".join(TAGS))
    shim = ROOT / "tests/.build/chat/npc_chat_providers.exe"
    shim.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["g++", "-static", "-o", str(shim),
                    "tools/llm_runner/test_provider_windows.cpp"], cwd=ROOT, check=True)
    with tempfile.TemporaryDirectory(prefix="caol-chat-") as scratch:
        for tag in args.tags or TAGS:
            profile = (Path(scratch) / tag).as_posix() + "/"
            subprocess.run([str(binary), "--user-dir", profile, "--drop-world",
                            "--rng-seed", "4721", f"[{tag}]"], cwd=ROOT, env=env, check=True)
    subprocess.run([sys.executable, "-B", "-m", "unittest",
                    "test_runner.RunnerFinalResponseTest",
                    "test_chatgpt_backend.ChatGPTPlanTest"],
                   cwd=ROOT / "tools/llm_runner", env=env, check=True)


if __name__ == "__main__":
    main()
