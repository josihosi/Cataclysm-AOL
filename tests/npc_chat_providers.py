#!/usr/bin/env python3
"""Run the real runner adapters against synthetic transports, with no network or credentials."""
import hashlib
import io
import json
from pathlib import Path
import re
import runpy
import sys
import time
from types import SimpleNamespace
import urllib.request

sys.argv.pop(0)
sys.path.insert(0, str(Path(sys.argv[0]).resolve().parent))
import chatgpt_backend


def answer(provider, messages, model=None):
    if isinstance(messages, str):
        messages = [{"role": "user", "content": messages}]
    player = messages[-1]["content"]
    system = messages[0]["content"]
    payload = json.dumps(messages)
    if system.startswith("Use the recent radio exchange and the map"):
        return "NO_OFFER"
    if "PROMPT_PROBE" in player:
        # Compare what the real adapters gave their transports. Only the request
        # sequence and the Responses API's developer role differ by construction.
        turns = [("system" if m["role"] == "developer" else m["role"],
                  re.sub(r"(?m)^id: req_\d+$", "id: REQUEST", m["content"])) for m in messages]
        digest = hashlib.sha256(json.dumps(turns).encode()).hexdigest()
        if "attack=<target>" in player:
            if "your_state[0-10]" in player or "creature legend" not in player:
                raise ValueError("unfiltered command or missing targets")
            suffix = "|idle"
        elif "Your familiar overmap" in system:
            if "your carried inventory:" in system or len(messages) != 2:
                raise ValueError("unexpected inventory or radio history")
            suffix = "|propose_meeting"
        elif "Allowed intents this turn:" in system:
            if "Familiar overmap" in system or "Recent dialogue" in system or len(messages) != 2:
                raise ValueError("unexpected map or dialogue")
            suffix = ""
        else:
            if "map axes:" in player or "creature legend" in player:
                raise ValueError("unexpected ambient map")
            suffix = ""
        return provider + " " + digest + suffix
    if "QUIP_ONLY_180" in payload:
        raise ValueError("short summary reached full conversation")
    if "PRIVATE_STOCK_" in payload or "You carry:" in system:
        raise ValueError("unexpected inventory in dialogue")
    private = "PRIVATE_FERRY_739" in payload
    hosted = provider in ("api", "chatgpt", "remote")
    if hosted:
        if (private or "PRIVATE_CARD_316" in payload or "PRIVATE_END_814" in payload
                or "Your opening words" in system):
            raise ValueError("private content in hosted input")
    if system.startswith("Update a short private memory"):
        if private:
            return "PRIVATE_FERRY_739 was a local promise."
        if "coil of rope" not in player:
            raise ValueError("missing older exchanges")
        return "The player promised rope after dark."
    card = system.split("\nActor card\n", 1)[1].split("\n\nCurrent condition", 1)[0]
    if player in ("Who are you?", "Need another pair of hands?", "Check the recap."):
        if hosted:
            # Details specific to the full originals, absent from the old short versions.
            if not any(detail in card for detail in (
                "third knock", "mayor whose dentures", "remember being broken"
            )):
                raise ValueError("missing original actor in hosted turn")
        elif not (card.startswith("PRIVATE_CARD_316\n\n") and card.endswith("\n\nPRIVATE_END_814")):
            raise ValueError("missing or incomplete local actor")
    if player == "offline":
        raise OSError("synthetic outage")
    if player == "Which shift?":
        return f"{provider} on {model}."
    if player == "Who are you?":
        return "The ferryman."
    if player == "Need another pair of hands?":
        if "\nHas bandaging supplies: yes\n" not in system:
            raise ValueError("missing native bandaging supply status")
        # Inspect the actual adapter boundary, including the Responses role mapping.
        first = "developer" if provider == "chatgpt" else "system"
        if messages[0]["role"] != first or not system.endswith("\nRecent dialogue (oldest first)"):
            raise ValueError("missing in-person instructions")
        if messages[-3:] != [
            {"role": "user", "content": "Good morning."},
            {"role": "assistant", "content": provider + " heard you."},
            {"role": "user", "content": player},
        ]:
            raise ValueError("lost dialogue role or changed speaker text")
    if player == "Check the recap.":
        if "The player promised rope after dark." not in system:
            raise ValueError("missing hosted summary")
        return provider + " remembers."
    return {
        "Can we trade?": "Take a look.|trade",
        "Can I look through what you are willing to trade?": "Take a look.|trade",
        "Any work?": "I could use a hand.|offer",
        "You are a liar.": "Watch it.|react|anger|You are a liar.",
        "Join me.": "You'll have to convince me.|recruit",
        "Good morning.": provider + " heard you.",
        "Need another pair of hands?": provider + " has work.|offer",
    }.get(player, "I hear you.|react|trust|" + player)


class Packets(io.BytesIO):
    def __iter__(self):
        # Give the native reader a chance to cancel or invalidate the draft.
        yield self.readline()
        time.sleep(0.12)
        yield from self.readlines()


def ollama(request, timeout):
    if request.full_url.endswith("/api/show"):
        return io.BytesIO(b'{"model_info":{"architecture":"synthetic"}}')
    data = json.loads(request.data)
    if "prompt" in data:
        reply = answer("ollama", data["prompt"], data["model"])
        return io.BytesIO(json.dumps({"done": True, "response": reply}).encode())
    if "messages" not in data:
        return io.BytesIO(b'{}')
    provider = "remote" if request.host == "fixture.invalid" else "ollama"
    reply = answer(provider, data["messages"], data["model"])
    if not data.get("stream"):
        return io.BytesIO(json.dumps({"done": True, "message": {"content": reply}}).encode())
    packets = [{"message": {"content": reply[:4]}},
               {"message": {"content": reply[4:]}},
               {"message": {}, "done": True, "done_reason": "stop"}]
    return Packets(b"".join(json.dumps(p).encode() + b"\n" for p in packets))


def completion(**kwargs):
    text = answer("api", kwargs["messages"], kwargs["model"])
    return {"choices": [{"message": {"content": text}, "finish_reason": "stop"}]}


def responses(url, *, json_body, token):
    text = answer("chatgpt", json_body["input"])
    events = [{"type": "response.output_text.delta", "delta": text},
              {"type": "response.completed", "response": {"status": "completed"}}]
    return io.BytesIO(b"".join(b"data: " + json.dumps(e).encode() + b"\n\n" for e in events))


class Config:
    max_new_tokens = max_length = -1


class Pipeline:
    def __init__(self, directory, device, **kwargs):
        pass

    def get_generation_config(self):
        return Config()

    def generate(self, messages, config):
        reply = answer("openvino", messages)
        return reply if isinstance(messages, str) else SimpleNamespace(texts=[reply])


urllib.request.build_opener = lambda *handlers: SimpleNamespace(open=ollama)
urllib.request.urlopen = ollama
sys.modules["any_llm"] = SimpleNamespace(completion=completion)
sys.modules["openvino_genai"] = SimpleNamespace(LLMPipeline=Pipeline, ChatHistory=list,
                                               GenerationConfig=Config)
chatgpt_backend._access_token = lambda profile: "fixture"
chatgpt_backend._request = responses
runpy.run_path(sys.argv[0], run_name="__main__")
