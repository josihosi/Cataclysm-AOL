"""Final-response contract at the real Ollama runner boundary; no inference."""
import argparse
import asyncio
import importlib
import socket
import io
import hashlib
import http.server
import os
import subprocess
import tempfile
import threading
import json
from types import SimpleNamespace
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import runner


class RunnerFinalResponseTest(unittest.TestCase):
    def test_local_dialogue_preview_is_speech_only_and_requires_normal_stop(self):
        chunks = [
            {"message": {"thinking": "private", "content": "<thi"}},
            {"message": {"content": "nk>hidden</think>Not yet."}},
            {"message": {"content": "|rea"}},
            {"message": {"content": "ct|anger|quote"}, "done": True, "done_reason": "stop"},
        ]

        def wire(packets):
            return io.BytesIO(b"".join(json.dumps(p).encode() + b"\n" for p in packets))

        def show():
            return io.BytesIO(b'{"model_info":{"architecture":"synthetic"}}')

        with patch.object(runner.urllib.request, "build_opener") as opener, patch.object(
                runner, "write_response") as emit:
            send = opener.return_value.open
            send.side_effect = [show(), wire(chunks)]
            reply = runner.local_ollama_chat("http://127.0.0.1:11434", {"model": "demo"}, "a")
            emit.assert_called_once_with({"request_id": "a", "speech_preview": "Not yet."})
            self.assertEqual(runner.ollama_final_text(reply), "Not yet.|react|anger|quote")
            send.side_effect = [show(), wire(chunks[:-1])]
            with self.assertRaises(ValueError):
                runner.local_ollama_chat("http://localhost", {"model": "demo"}, "b")
            send.side_effect = [show(), wire([{"done": True, "done_reason": "length"}])]
            with self.assertRaises(ValueError):
                runner.local_ollama_chat("http://localhost", {"model": "demo"}, "c")
            send.reset_mock()
            send.side_effect = [io.BytesIO(b'{"remote_host":"cloud"}')]
            with self.assertRaises(ValueError):
                runner.local_ollama_chat("http://localhost", {"model": "alias", "messages": ["private"]}, None)
            self.assertEqual(send.call_count, 1)
            self.assertNotIn(b"private", send.call_args.args[0].data)

    def test_nonstreamed_dialogue_requires_complete_text_and_no_provider_tools(self):
        turns = [{"role": "user", "content": "Good morning."}]
        request = {"request_id": "chat", "messages": turns, "prompt": "Good morning.",
                   "repetition_penalty": 1.0, "in_person": True}
        args = argparse.Namespace(api_provider="openai", api_model="fixture", api_key_env="",
                                  ollama_model="fixture", ollama_url="http://fixture.invalid")
        for reason in ("length", "content_filter", "tool_calls"):
            completion = unittest.mock.Mock(return_value={"choices": [{
                "message": {"content": "All right.|trade"}, "finish_reason": reason,
            }]})
            with patch.dict(sys.modules, {"any_llm": SimpleNamespace(completion=completion)}), \
                 patch.object(sys, "stdin", io.StringIO(json.dumps(request))), \
                 patch.object(sys, "stdout", io.StringIO()) as reply:
                self.assertEqual(runner.run_api_mode(args, None), 0)
                self.assertFalse(json.loads(reply.getvalue())["ok"])
        truncated = {"message": {"content": "All right.|trade"}, "done": False}
        with patch.object(runner.urllib.request, "urlopen",
                          return_value=io.BytesIO(json.dumps(truncated).encode())), \
             patch.object(sys, "stdin", io.StringIO(json.dumps(request))), \
             patch.object(sys, "stdout", io.StringIO()) as reply:
            self.assertEqual(runner.run_ollama_mode(args, None), 0)
            self.assertFalse(json.loads(reply.getvalue())["ok"])

    def test_radio_turns_are_preserved_by_all_three_backends(self):
        turns = [
            {"role": "user", "content": "Radio check."},
            {"role": "assistant", "content": "Dean here."},
            {"role": "user", "content": "Can you meet at the trailhead?"},
        ]
        request = {"request_id": "radio", "prompt": "Readable radio log", "messages": turns}
        incoming = json.dumps(request)
        completion = unittest.mock.Mock(return_value={"choices": [
            {"message": {"content": "I'll meet you there."}},
        ]})
        args = argparse.Namespace(api_provider="openai", api_model="fixture", api_key_env="",
                                  ollama_model="fixture", ollama_url="http://127.0.0.1:11434")
        with patch.dict(sys.modules, {"any_llm": SimpleNamespace(completion=completion)}), \
             patch.object(sys, "stdin", io.StringIO(incoming)), patch.object(sys, "stdout", io.StringIO()):
            self.assertEqual(runner.run_api_mode(args, None), 0)
        self.assertEqual(completion.call_args.kwargs["messages"], turns)
        self.assertNotIn("max_tokens", completion.call_args.kwargs)

        http_reply = unittest.mock.MagicMock()
        http_reply.__enter__.return_value.read.return_value = json.dumps({
            "message": {"content": "I'll meet you there."},
        }).encode()
        outgoing = io.StringIO()
        with patch.object(runner.urllib.request, "urlopen", return_value=http_reply) as urlopen, \
             patch.object(sys, "stdin", io.StringIO(incoming)), patch.object(sys, "stdout", outgoing):
            self.assertEqual(runner.run_ollama_mode(args, None), 0)
        sent = urlopen.call_args.args[0]
        self.assertTrue(sent.full_url.endswith("/api/chat"))
        self.assertEqual(json.loads(sent.data)["messages"], turns)
        self.assertEqual(json.loads(sent.data)["options"]["num_predict"], -1)
        self.assertEqual(json.loads(outgoing.getvalue())["text"], "I'll meet you there.")

        class VisualPipeline:
            generate = unittest.mock.Mock(return_value=SimpleNamespace(texts=["I'll meet you there."]))

        with patch.dict(sys.modules, {"openvino_genai": SimpleNamespace(
                VLMPipeline=VisualPipeline, ChatHistory=list)}):
            pipe = VisualPipeline()
            self.assertEqual(runner.generate_openvino_text(pipe, request["prompt"], None, turns),
                             "I'll meet you there.")
        self.assertEqual(pipe.generate.call_args.args, (turns,))

    def test_openvino_split_model_uses_the_text_only_vlm_generate_route(self):
        config = object()

        class SplitPipeline:
            def __init__(self, model_dir, device, **properties):
                self.properties = properties

            def get_tokenizer(self):
                return SimpleNamespace(set_chat_template=lambda template: setattr(self, "template", template))

            def generate(self, prompt, *, images, generation_config):
                self.request = (prompt, images, generation_config)
                return SimpleNamespace(texts=["On the radio."])

        with tempfile.TemporaryDirectory() as directory, \
             patch.dict(sys.modules, {"openvino_genai": SimpleNamespace(VLMPipeline=SplitPipeline,
                                                                         ChatHistory=list)}):
            for name in ("openvino_language_model.xml", "openvino_text_embeddings_model.xml"):
                (Path(directory) / name).touch()
            (Path(directory) / "chat_template.jinja").write_text("model chat template", encoding="utf-8")
            pipe = runner.load_pipeline(directory, "NPU", "", npu_prompt_capacity=2048)
            self.assertEqual(pipe.properties, {"DEVICE_PROPERTIES": {"NPU": {
                "ENABLE_CPU_FALLBACK": "NO", "MAX_PROMPT_LEN": 2048,
            }}})
            self.assertEqual(pipe.template, "model chat template")
            self.assertEqual(runner.generate_openvino_text(pipe, "Radio check.", config),
                             "On the radio.")
            self.assertEqual(pipe.request, ("Radio check.", [], config))
            radio_prompt = "Situation\nchannel: 19\n\n<System>\nBe a survivor on the radio.\n</System>\n"
            self.assertEqual(runner.generate_openvino_text(pipe, radio_prompt, config), "On the radio.")
            self.assertEqual(pipe.request, ([
                {"role": "system", "content": "Be a survivor on the radio."},
                {"role": "user", "content": "Situation\nchannel: 19"},
            ], [], config))
            self.assertEqual(runner.npu_prompt_capacity_from_error(
                "VLM pipeline on NPU may only process input embeddings up to 1024 tokens. "
                "1153 is passed."), 2048)

    def test_npu_replays_the_full_request_and_reuses_the_larger_context(self):
        args = argparse.Namespace(model_dir="fixture-model", cache_dir="fixture-cache",
                                  device="NPU", force_npu=True)
        first = {"request_id": "first", "prompt": "Full conversation with earlier turns."}
        second = {"request_id": "second", "prompt": "Another transmission."}
        initial_pipe, larger_pipe = object(), object()
        output = io.StringIO()
        rejected = {"ok": False, "request_id": "first", "error":
                    "Stateful LLM pipeline on NPU may only process prompts or hold chat history "
                    "up to 1024 tokens. 1344 is passed."}
        replies = [rejected, {"ok": True, "request_id": "first", "text": "First reply."},
                   {"ok": True, "request_id": "second", "text": "Second reply."}]
        with patch.object(runner, "ensure_npu_only"), \
             patch.object(runner, "build_tokenizer", return_value=None), \
             patch.object(runner, "load_pipeline", side_effect=[initial_pipe, larger_pipe]) as load, \
             patch.object(runner, "handle_request", side_effect=replies) as generate, \
             patch.object(sys, "stdin", io.StringIO("\n".join(map(json.dumps, (first, second))))), \
             patch.object(sys, "stdout", output):
            self.assertEqual(runner.run_openvino_mode(args, None), 0)

        self.assertEqual(load.call_args_list, [
            unittest.mock.call("fixture-model", "NPU", "fixture-cache"),
            unittest.mock.call("fixture-model", "NPU", "fixture-cache", npu_prompt_capacity=2048),
        ])
        self.assertEqual([(call.args[0], call.args[2]) for call in generate.call_args_list],
                         [(initial_pipe, first), (larger_pipe, first), (larger_pipe, second)])
        self.assertEqual(list(map(json.loads, output.getvalue().splitlines())), replies[1:])

    def test_api_stdio_forwards_controls_and_refuses_empty_or_unsupported_content(self):
        captured = []
        replies = iter([
            SimpleNamespace(choices=[SimpleNamespace(message=SimpleNamespace(content=None))]),
            {"choices": [{"message": {"content": ""}}]},
            SimpleNamespace(choices=[SimpleNamespace(message=SimpleNamespace(content="Ready.|idle"))]),
        ])

        def complete(**kwargs):
            captured.append(kwargs)
            return next(replies)

        requests = [{"request_id": str(i), "prompt": "unchanged prompt", "max_tokens": 256,
                     "temperature": 0, "top_p": 0.75, "repetition_penalty": 1.0}
                    for i in range(3)]
        requests.append(dict(requests[0], request_id="unsupported", repetition_penalty=1.2))
        output = io.StringIO()
        args = argparse.Namespace(api_provider="openai", api_model="fixture", api_key_env="")
        with patch.dict(sys.modules, {"any_llm": SimpleNamespace(completion=complete)}), \
             patch.object(sys, "stdin", io.StringIO("\n".join(map(json.dumps, requests)))), \
             patch.object(sys, "stdout", output):
            self.assertEqual(runner.run_api_mode(args, None), 0)
        rows = list(map(json.loads, output.getvalue().splitlines()))
        self.assertEqual([r["ok"] for r in rows], [False, False, True, False])
        self.assertEqual([r["text"] for r in rows[:3]], ["", "", "Ready.|idle"])
        self.assertTrue(all("no usable text" in r["error"] for r in rows[:2]))
        self.assertIn("unsupported", rows[3]["error"])
        self.assertEqual(len(captured), 3)
        for kwargs in captured:
            self.assertEqual(kwargs["messages"], [{"role": "user", "content": "unchanged prompt"}])
            self.assertNotIn("max_tokens", kwargs)
            self.assertNotIn("temperature", kwargs)
            self.assertNotIn("top_p", kwargs)
            self.assertNotIn("repetition_penalty", kwargs)
            self.assertNotIn("frequency_penalty", kwargs)
            self.assertNotIn("reasoning_effort", kwargs)
        for row in rows[:3]:
            self.assertEqual(row["metrics"]["generation_settings"],
                             {})
            self.assertEqual(row["metrics"]["sampling"], "provider_default")
            self.assertEqual(row["metrics"]["ignored_sampling_settings"],
                             {"temperature": 0, "top_p": 0.75})
            self.assertEqual(row["metrics"]["unsupported_settings"]["repetition_penalty"],
                             {"requested": 1.0, "supported": False, "applied": False, "neutral": True})

    def test_installed_openai_adapter_omits_sampling_and_output_caps_without_network(self):
        try:
            from openai import AsyncOpenAI
            import any_llm
        except ImportError:
            self.skipTest("optional any-llm API dependency is not installed")
        captured = []

        probe = AsyncOpenAI(api_key="fixture-no-network")
        client_type = type(probe._client)
        asyncio.run(probe.close())

        async def send(client, request, *args, **kwargs):
            captured.append(json.loads(request.content))
            transport = importlib.import_module(type(request).__module__.split(".")[0])
            return transport.Response(200, request=request, json={
                "id": "fixture", "object": "chat.completion", "created": 0, "model": "fixture",
                "choices": [{"index": 0, "finish_reason": "length" if len(captured) == 1 else "stop",
                             "message": {"role": "assistant", "content":
                                         "" if len(captured) == 1 else "Ready.|idle"}}],
                "usage": {"prompt_tokens": 100, "completion_tokens": 256, "total_tokens": 356,
                          "completion_tokens_details": {"reasoning_tokens": 250}}})

        request = {"request_id": "wire", "prompt": "unchanged prompt", "max_tokens": 256,
                   "temperature": 0.6, "top_p": 0.9, "repetition_penalty": 1.0}
        args = argparse.Namespace(api_provider="openai", api_model="gpt-6-luna",
                                  api_key_env="COMPANION_FIXTURE_API_KEY")
        output = io.StringIO()
        # Intercept the actual SDK client (recent OpenAI versions use httpx2).
        # Forbid network independently so a changed transport cannot escape the fixture.
        # Windows needs a loopback socket pair to construct the event loop itself.
        with asyncio.Runner(), patch.object(client_type, "send", send), \
             patch.object(socket, "getaddrinfo", side_effect=AssertionError("network forbidden")), \
             patch.object(socket.socket, "connect", side_effect=AssertionError("network forbidden")), \
             patch.object(socket.socket, "connect_ex", side_effect=AssertionError("network forbidden")), \
             patch.dict(os.environ, {"COMPANION_FIXTURE_API_KEY": "fixture-no-network"}), \
             patch.object(sys, "stdin", io.StringIO(json.dumps(request) + "\n" +
                                                  json.dumps(dict(request, request_id="after", max_tokens=128)))), \
             patch.object(sys, "stdout", output):
            self.assertEqual(runner.run_api_mode(args, None), 0)
        empty, reply = map(json.loads, output.getvalue().splitlines())
        self.assertFalse(empty["ok"])
        self.assertEqual(empty["text"], "")
        self.assertIn("no usable text", empty["error"])
        self.assertTrue(reply["ok"], reply)
        self.assertEqual(reply["text"], "Ready.|idle")
        self.assertEqual(empty["metrics"]["completion"]["finish_reason"], "length")
        self.assertEqual(empty["metrics"]["completion"]["usage"]["completion_tokens_details"]["reasoning_tokens"], 250)
        self.assertEqual(len(captured), 2)
        self.assertTrue(all("max_completion_tokens" not in body and "max_tokens" not in body
                            for body in captured))
        for body in captured:
            self.assertEqual(body["model"], "gpt-6-luna")
            self.assertEqual(body["messages"], [{"role": "user", "content": "unchanged prompt"}])
            for name in ("temperature", "top_p", "repetition_penalty", "frequency_penalty", "reasoning_effort"):
                self.assertNotIn(name, body)

    def test_api_defaults_do_not_depend_on_model_or_provider(self):
        for provider, model in (("openai", "gpt-4.1-mini"), ("mistral", "fixture")):
            with self.subTest(provider=provider, model=model):
                request = {"request_id": "defaults", "prompt": "unchanged prompt", "max_tokens": 128}
                output = io.StringIO()
                args = argparse.Namespace(api_provider=provider, api_model=model, api_key_env="")
                complete = unittest.mock.Mock(return_value={"choices": [{"message": {"content": "Ready.|idle"}}]})
                with patch.dict(sys.modules, {"any_llm": SimpleNamespace(completion=complete)}), \
                     patch.object(sys, "stdin", io.StringIO(json.dumps(request))), \
                     patch.object(sys, "stdout", output):
                    self.assertEqual(runner.run_api_mode(args, None), 0)
                complete.assert_called_once_with(model=model, provider=provider,
                                                messages=[{"role": "user", "content": "unchanged prompt"}],
                                                api_key="")
                row = json.loads(output.getvalue())
                self.assertTrue(row["ok"])
                self.assertEqual(row["metrics"]["sampling"], "provider_default")
                self.assertEqual(row["metrics"]["ignored_sampling_settings"], {})

    def test_stdio_reaches_existing_sanitizer_and_recovers_next_request(self):
        captured = []

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                data = self.rfile.read(int(self.headers["Content-Length"]))
                captured.append(json.loads(data))
                body = json.dumps({"response": "Ready.|idle", "thinking": ""}).encode()
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        # Cross the text decoder's buffer boundary with valid multibyte text.
        valid_prompt = "inventory " + "é界🙂" * 1200 + " replacement: \ufffd"
        valid = json.dumps({"request_id": "valid", "prompt": valid_prompt,
                            "max_tokens": 9}, ensure_ascii=False).encode() + b"\n"
        malformed = b'{"request_id":"bytes","prompt":"bag\xe2 \xba","max_tokens":7}\n'
        invalid_json = b'{"request_id":"json",broken}\n'
        after = b'{"request_id":"after","prompt":"after"}\n'
        expected = runner.read_request(malformed.decode("utf-8", "surrogateescape"))
        with http.server.HTTPServer(("127.0.0.1", 0), Handler) as server:
            thread = threading.Thread(target=server.serve_forever,
                                      kwargs={"poll_interval": 0.01})
            thread.start()
            try:
                result = subprocess.run(
                    [sys.executable, runner.__file__, "--backend", "ollama",
                     "--ollama-url", f"http://127.0.0.1:{server.server_port}",
                     "--ollama-model", "transport-fixture"],
                    input=valid + malformed + invalid_json + after,
                    stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                    env=dict(os.environ, PYTHONIOENCODING="utf-8"), timeout=15)
            finally:
                server.shutdown()
                thread.join(timeout=5)
                self.assertFalse(thread.is_alive())
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace"))
        replies = [json.loads(line) for line in result.stdout.splitlines()]
        self.assertEqual([r["request_id"] for r in replies],
                         ["valid", "bytes", "unknown", "after"])
        self.assertEqual([r["ok"] for r in replies], [True, True, False, True])
        self.assertEqual(len(captured), 3)
        self.assertEqual(hashlib.sha256(captured[0]["prompt"].encode()).hexdigest(),
                         hashlib.sha256(valid_prompt.encode()).hexdigest())
        self.assertEqual(captured[1]["prompt"], expected["prompt"])
        self.assertEqual(captured[1]["prompt"], "bag\ufffd \ufffd")
        self.assertEqual(captured[2]["prompt"], "after")
        self.assertEqual([r["options"]["num_predict"] for r in captured], [-1, -1, -1])
        self.assertTrue(all(r["options"]["temperature"] == 0.6 for r in captured))
        self.assertTrue(all(r["think"] is False for r in captured))
        self.assertTrue(all(r["model"] == "transport-fixture" for r in captured))

    def test_debug_events_bind_only_matching_run_ids_and_stay_opt_in(self):
        with patch.dict(runner.os.environ, {"OPENCLAW_HARNESS_RUN_ID": "run-a",
                                          "OPENCLAW_HARNESS_SEMANTIC_RUN_ID": "run-a"}):
            before = runner.EVENT_SEQUENCE
            runner.request_event(None, "llm_request_started", {"request_id": "req_0"})
            self.assertEqual(runner.EVENT_SEQUENCE, before)
            output = io.StringIO()
            runner.request_event(output, "llm_request_started", {"request_id": "req_0"})
            self.assertEqual(json.loads(output.getvalue())["run_id"], "run-a")
        with patch.dict(runner.os.environ, {"OPENCLAW_HARNESS_RUN_ID": "run-a",
                                          "OPENCLAW_HARNESS_SEMANTIC_RUN_ID": "run-b"}):
            output = io.StringIO()
            runner.request_event(output, "llm_request_started", {"request_id": "req_0"})
            self.assertIsNone(json.loads(output.getvalue())["run_id"])

    def test_ollama_request_explicitly_disables_thinking(self):
        raw = {"response": "Holding.|wait_here", "thinking": "diagnostic only"}
        with patch.object(runner.urllib.request, "urlopen", return_value=io.BytesIO(json.dumps(raw).encode())) as send:
            self.assertEqual(runner.ollama_generate("http://127.0.0.1:11434", "installed-model", "game snapshot", 0.6), raw)
        request = send.call_args.args[0]
        self.assertEqual(request.full_url, "http://127.0.0.1:11434/api/generate")
        self.assertEqual(json.loads(request.data), {
            "model": "installed-model", "prompt": "game snapshot", "stream": False,
            "think": False, "options": {"temperature": 0.6, "num_predict": -1},
        })

    def test_ollama_adapters_preserve_wire_policy_and_response_lifetime(self):
        import background_summarizer as summary
        for adapter, policy in ((runner.ollama_generate, {"think": False}),
                                (summary.ollama_generate, {})):
            with self.subTest(adapter=adapter.__module__):
                raw = {"response": "Prêt.|idle", "thinking": "not final"}
                response = io.BytesIO(json.dumps(raw, ensure_ascii=False).encode("utf-8"))
                with patch.object(runner.urllib.request, "urlopen", return_value=response) as send:
                    self.assertEqual(adapter("http://fixture///", "installed-model", "café 界🙂", .6), raw)
                request = send.call_args.args[0]
                expected = {"model": "installed-model", "prompt": "café 界🙂", "stream": False,
                            **policy, "options": {"temperature": .6, "num_predict": -1}}
                self.assertEqual(request.data, json.dumps(expected).encode("utf-8"))
                self.assertEqual(request.full_url, "http://fixture/api/generate")
                self.assertEqual(request.get_method(), "POST")
                self.assertEqual(request.get_header("Content-type"), "application/json")
                self.assertEqual(send.call_args.kwargs, {"timeout": 600})
                self.assertTrue(response.closed)
                if adapter is summary.ollama_generate:
                    self.assertNotIn("think", json.loads(request.data))

    def test_ollama_adapters_propagate_transport_errors_without_retry(self):
        import background_summarizer as summary
        errors = [runner.urllib.error.HTTPError("http://fixture", 503, "fixture failure", {}, None),
                  runner.urllib.error.URLError("fixture unavailable"), TimeoutError("fixture timeout")]
        for adapter in (runner.ollama_generate, summary.ollama_generate):
            for error in errors:
                with self.subTest(adapter=adapter.__module__, error=type(error).__name__), \
                     patch.object(runner.urllib.request, "urlopen", side_effect=error) as send:
                    with self.assertRaises(type(error)) as caught:
                        adapter("http://fixture", "unchanged", "unchanged", .6)
                    self.assertIs(caught.exception, error)
                    send.assert_called_once()

    def test_ollama_adapters_close_invalid_responses_and_keep_strict_decoding(self):
        import background_summarizer as summary
        for adapter in (runner.ollama_generate, summary.ollama_generate):
            for body, error_type in ((b'\xff', UnicodeDecodeError), (b'{broken', json.JSONDecodeError)):
                response = io.BytesIO(body)
                with self.subTest(adapter=adapter.__module__, body=body), \
                     patch.object(runner.urllib.request, "urlopen", return_value=response) as send:
                    with self.assertRaises(error_type):
                        adapter("http://fixture", "unchanged", "unchanged", .6)
                    self.assertTrue(response.closed)
                    send.assert_called_once()

    def test_ollama_stdio_actual_transport_recovers_after_error_and_empty_final(self):
        args = argparse.Namespace(ollama_model="installed-model", ollama_url="http://fixture")
        requests = [{"request_id": name, "prompt": "unchanged"} for name in ("error", "empty", "after")]
        output, log = io.StringIO(), io.StringIO()
        replies = [runner.urllib.error.URLError("fixture unavailable"),
                   io.BytesIO(json.dumps({"response": "", "thinking": "PRIVATE_REASONING"}).encode()),
                   io.BytesIO(json.dumps({"response": "Ready.|idle"}).encode())]
        with patch.object(runner.urllib.request, "urlopen", side_effect=replies) as send, \
             patch.object(sys, "stdin", io.StringIO("\n".join(map(json.dumps, requests)))), \
             patch.object(sys, "stdout", output):
            self.assertEqual(runner.run_ollama_mode(args, log), 0)
        rows = list(map(json.loads, output.getvalue().splitlines()))
        self.assertEqual([r["request_id"] for r in rows], ["error", "empty", "after"])
        self.assertEqual([r["ok"] for r in rows], [False, False, True])
        self.assertIn("fixture unavailable", rows[0]["error"])
        self.assertIn("no acceptable final text", rows[1]["error"])
        self.assertEqual(rows[1]["text"], "")
        self.assertEqual(rows[2]["text"], "Ready.|idle")
        self.assertNotIn("PRIVATE_REASONING", output.getvalue() + log.getvalue())
        self.assertEqual(send.call_count, 3)
        self.assertTrue(all(json.loads(call.args[0].data)["think"] is False
                            for call in send.call_args_list))

    def test_summary_actual_transport_keeps_invalid_text_retry_and_prompt_stages(self):
        import background_summarizer as summary
        args = argparse.Namespace(retry_invalid=1, debug_io=False, debug_invalid=False,
                                  temperature=.4, ollama_url="http://fixture", ollama_model="summary-model")
        final = "brave, loyal, resourceful, calm, clever | We should keep moving."
        replies = [io.BytesIO(json.dumps({"response": text}).encode())
                   for text in ("", "<think>unfinished", final)]
        with patch.object(runner.urllib.request, "urlopen", side_effect=replies) as send, \
             patch.object(summary, "build_prompt_from_text", side_effect=["default", "strict"]) as prompt:
            result = summary.generate_summary_text("unchanged", "fixture", args, "ollama", None)
        self.assertEqual(result, ("brave, loyal, resourceful, calm, clever", "We should keep moving."))
        self.assertEqual(prompt.call_args_list, [unittest.mock.call("unchanged", strict=False),
                                               unittest.mock.call("unchanged", strict=True)])
        payloads = [json.loads(call.args[0].data) for call in send.call_args_list]
        self.assertEqual([p["prompt"] for p in payloads], ["default", "default", "strict"])
        self.assertTrue(all("think" not in p for p in payloads))

    def test_summary_does_not_retry_transport_failure_as_invalid_text(self):
        import background_summarizer as summary
        args = argparse.Namespace(retry_invalid=3, debug_io=False, debug_invalid=False,
                                  temperature=.4, ollama_url="http://fixture", ollama_model="summary-model")
        error = TimeoutError("fixture timeout")
        with patch.object(runner.urllib.request, "urlopen", side_effect=error) as send, \
             patch.object(summary, "build_prompt_from_text", return_value="unchanged") as prompt:
            with self.assertRaises(TimeoutError) as caught:
                summary.generate_summary_text("unchanged", "fixture", args, "ollama", None)
        self.assertIs(caught.exception, error)
        send.assert_called_once()
        prompt.assert_called_once_with("unchanged", strict=False)

    def test_ollama_unload_keeps_distinct_payload_timeout_and_failure_policy(self):
        log = io.StringIO()
        response = io.BytesIO(b'closed\xff')
        with patch.object(runner.urllib.request, "urlopen", return_value=response) as send:
            runner.ollama_unload("http://fixture/", "installed-model", log)
        self.assertEqual(json.loads(send.call_args.args[0].data),
                         {"model": "installed-model", "keep_alive": 0, "stream": False})
        self.assertEqual(send.call_args.kwargs, {"timeout": 30})
        self.assertIn("closed\ufffd", log.getvalue())
        self.assertTrue(response.closed)
        with patch.object(runner.urllib.request, "urlopen", side_effect=TimeoutError("fixture timeout")) as send:
            runner.ollama_unload("http://fixture", "installed-model", log)
        self.assertIn("ollama unload exception: fixture timeout", log.getvalue())
        send.assert_called_once()

    def run_response(self, raw):
        args = argparse.Namespace(ollama_model="installed-model", ollama_url="http://127.0.0.1:11434")
        request = {"request_id": "native-request", "prompt": "game snapshot", "max_tokens": 256}
        incoming = io.StringIO(json.dumps(request) + "\n")
        outgoing, log = io.StringIO(), io.StringIO()
        with patch.object(runner.sys, "stdin", incoming), patch.object(runner.sys, "stdout", outgoing), patch.object(runner, "ollama_generate", return_value=raw):
            self.assertEqual(runner.run_ollama_mode(args, log), 0)
        result = json.loads(outgoing.getvalue())
        self.assertEqual(result["request_id"], "native-request")
        # Backend stop/count metadata survives; reasoning bodies do not.
        self.assertIn("ollama response metadata:", log.getvalue())
        reasoning = raw.get("thinking", "")
        if reasoning:
            self.assertNotIn(reasoning, log.getvalue())
        return result

    def test_lifecycle_separates_pending_emission_and_native_application(self):
        args = argparse.Namespace(ollama_model="installed-model", ollama_url="http://127.0.0.1:11434")
        request = {"request_id": "req_42", "prompt": "unique private utterance", "max_tokens": 256}
        incoming, outgoing, log = io.StringIO(json.dumps(request) + "\n"), io.StringIO(), io.StringIO()
        def events():
            return [json.loads(line) for line in log.getvalue().splitlines() if line.startswith("{")]
        def calculate(*args):
            self.assertEqual([event["event"] for event in events()], ["llm_request_started"])
            self.assertEqual(outgoing.getvalue(), "")
            return {"response": "Ready.|wait_here", "thinking": ""}
        with patch.object(runner.sys, "stdin", incoming), patch.object(runner.sys, "stdout", outgoing), patch.object(runner, "ollama_generate", side_effect=calculate):
            self.assertEqual(runner.run_ollama_mode(args, log), 0)
        started, completed = events()
        self.assertEqual(completed["event"], "llm_response_emitted")
        self.assertEqual(completed["request_id"], started["request_id"])
        self.assertEqual(completed["runner_pid"], started["runner_pid"])
        self.assertEqual(started["prompt_sha256"], hashlib.sha256(request["prompt"].encode()).hexdigest())
        self.assertEqual(completed["response_sha256"], hashlib.sha256(outgoing.getvalue().strip().encode()).hexdigest())
        self.assertNotIn("applied", completed)
        # Detailed game evidence is retained for exact utterance queries; it is
        # still scoped to this runner process and proves emission, not application.
        self.assertEqual(started["payload"], request)
        self.assertEqual(completed["payload"], json.loads(outgoing.getvalue()))
        self.assertEqual(started["process_instance"], completed["process_instance"])
        self.assertGreater(completed["sequence"], started["sequence"])

    def test_failed_emission_does_not_log_completion_and_error_is_not_success(self):
        log = io.StringIO()
        class Broken(io.StringIO):
            def flush(self):
                raise BrokenPipeError("native consumer exited")
        with patch.object(runner.sys, "stdout", Broken()):
            with self.assertRaises(BrokenPipeError):
                runner.write_response({"request_id": "req_1", "ok": True}, log_fp=log)
        self.assertEqual(log.getvalue(), "")
        with patch.object(runner.sys, "stdout", io.StringIO()):
            runner.write_response({"request_id": "req_2", "ok": False, "error": "backend failed"}, log_fp=log)
        self.assertIs(json.loads(log.getvalue())["ok"], False)

    def test_runner_rejects_thought_only_without_logging_reasoning(self):
        for raw in (
            {"response": "<|channel>thought\nThinking Process: follow_close", "done_reason": "length"},
            {"response": "<think>Thinking Process: follow_close", "done_reason": "length"},
            {"response": "", "thinking": "Reasoning without an answer", "done_reason": "length"},
            {"response": "<|channel>thought\nOnly reasoning<channel|>"},
        ):
            with self.subTest(raw=raw):
                result = self.run_response(raw)
                self.assertFalse(result["ok"])
                self.assertEqual(result["text"], "")
                self.assertIn("no acceptable final text", result["error"])

    def test_runner_keeps_final_field_and_supported_plain_formats(self):
        for text in ("Holding here.|hold_position", "Speech|bogus follow_close", "Moving+move=-20,+20 wait_here"):
            with self.subTest(text=text):
                result = self.run_response({"response": text, "thinking": ""})
                self.assertTrue(result["ok"])
                self.assertEqual(result["text"], text)

    def test_self_test_uses_same_nonthinking_final_text_contract(self):
        args = argparse.Namespace(ollama_model="installed-model", ollama_url="http://127.0.0.1:11434", self_test_prompt="fixture", max_tokens=256)
        for raw, expected in (({"response": "Ready"}, 0),
                              ({"response": "Ready", "thinking": "leak"}, 0),
                              ({"response": "<|channel>thought\nunfinished"}, 1)):
            with self.subTest(raw=raw), patch.object(runner, "ollama_generate", return_value=raw), patch.object(runner.sys, "stdout", io.StringIO()), patch.object(runner.sys, "stderr", io.StringIO()):
                self.assertEqual(runner.run_ollama_self_test(args, io.StringIO()), expected)

    def test_reasoning_prefix_and_structured_reasoning_keep_only_final(self):
        for raw in (
            {"response": "<think>SECRET_THOUGHT|attack=a|drop:item_1</think>Holding.|wait_here"},
            {"response": "<|channel>thought\nSECRET_THOUGHT|panic_on<channel|>Holding.|wait_here"},
            {"response": "Holding.|wait_here", "thinking": "SECRET_THOUGHT|attack=a"},
        ):
            with self.subTest(raw=raw):
                result = self.run_response(raw)
                self.assertTrue(result["ok"], result)
                self.assertEqual(result["text"], "Holding.|wait_here")

    def test_api_metadata_keeps_only_nonsecret_stop_usage_and_presence(self):
        request = {"request_id": "metadata", "prompt": "unchanged", "max_tokens": 1}
        replies = [
            {"choices": [{"finish_reason": "length", "message": {
                "content": None, "refusal": "PRIVATE_REFUSAL", "tool_calls": [{"arguments": "PRIVATE_TOOL"}]
            }}], "usage": {"completion_tokens": 477, "prompt_tokens": 100, "total_tokens": 577,
                           "completion_tokens_details": {"reasoning_tokens": 468, "private": "PRIVATE_USAGE"}}},
            {"choices": [{"finish_reason": "stop", "message": {"content": [
                {"type": "reasoning", "text": "PRIVATE_REASONING|attack=a"},
                {"type": "output_text", "text": "Ready.|idle"}
            ]}}]},
        ]
        output, log = io.StringIO(), io.StringIO()
        args = argparse.Namespace(api_provider="openai", api_model="fixture", api_key_env="")
        with patch.dict(sys.modules, {"any_llm": SimpleNamespace(completion=unittest.mock.Mock(side_effect=replies))}), \
             patch.object(sys, "stdin", io.StringIO("\n".join(json.dumps(request) for _ in replies))), \
             patch.object(sys, "stdout", output):
            self.assertEqual(runner.run_api_mode(args, log), 0)
        empty, final = map(json.loads, output.getvalue().splitlines())
        self.assertFalse(empty["ok"])
        meta = empty["metrics"]["completion"]
        self.assertEqual(meta["finish_reason"], "length")
        self.assertEqual(meta["usage"]["completion_tokens_details"], {"reasoning_tokens": 468})
        self.assertIsNone(meta["content_chars"])
        self.assertEqual(meta["content_type"], "NoneType")
        self.assertTrue(meta["content_present"])
        self.assertTrue(meta["refusal_present"])
        self.assertTrue(meta["tool_calls_present"])
        self.assertEqual(final["text"], "Ready.|idle")
        self.assertIsNone(final["metrics"]["completion"]["usage"])
        for secret in ("PRIVATE_REFUSAL", "PRIVATE_TOOL", "PRIVATE_USAGE", "PRIVATE_REASONING"):
            self.assertNotIn(secret, log.getvalue() + output.getvalue())

    def test_openvino_caller_uses_sdk_unlimited_sentinels_and_final_suffix(self):
        size_max = (1 << (8 * __import__("struct").calcsize("P"))) - 1
        config = SimpleNamespace(max_new_tokens=size_max, max_length=size_max)
        sdk = SimpleNamespace(GenerationConfig=lambda: config)
        for raw, expected in (
            ("<think>PRIVATE|panic_on</think>Ready.|wait_here", "Ready.|wait_here"),
            ("<think>PRIVATE|panic_on", ""),
            (" ".join(["word"] * 300), " ".join(["word"] * 300)),
        ):
            with self.subTest(raw=raw):
                pipe = SimpleNamespace(
                    generate=unittest.mock.Mock(return_value=raw),
                    get_generation_config=lambda: SimpleNamespace(max_new_tokens=8, max_length=16, eos_token_id=42),
                )
                with patch.dict(sys.modules, {"openvino_genai": sdk}):
                    row = runner.handle_request(pipe, None, {"request_id": "local", "prompt": "unchanged", "max_tokens": 1},
                                                build_time_ms=0, total_load_time_ms=0, log_fp=None)
                self.assertEqual(row["text"], expected)
                self.assertEqual(row["ok"], bool(expected))
                self.assertEqual(pipe.generate.call_args.kwargs, {})
                config_used = pipe.generate.call_args.args[1]
                self.assertEqual(config_used.max_new_tokens, size_max)
                self.assertEqual(config_used.max_length, size_max)
                self.assertEqual(config_used.temperature, .6)
                self.assertEqual(config_used.eos_token_id, 42)

    def test_summary_backends_have_no_application_cap_or_reasoning_recovery(self):
        import background_summarizer as summary
        size_max = (1 << (8 * __import__("struct").calcsize("P"))) - 1
        sdk = SimpleNamespace(GenerationConfig=lambda: SimpleNamespace(max_new_tokens=size_max, max_length=size_max))
        args = argparse.Namespace(retry_invalid=0, debug_io=True, debug_invalid=True,
                                  temperature=.4, top_p=.9, repetition_penalty=1., max_tokens=1)
        final = "brave, loyal, resourceful, calm, clever | We should keep moving."
        for backend in ("openvino", "ollama"):
            for raw, expected in (("<think>PRIVATE_REASONING|attack=a</think>" + final, True),
                                  ("<think>PRIVATE_REASONING|attack=a", False)):
                with self.subTest(backend=backend, valid=expected):
                    output = io.StringIO()
                    pipe = SimpleNamespace(
                        generate=unittest.mock.Mock(return_value=raw),
                        get_generation_config=lambda: SimpleNamespace(max_new_tokens=8, max_length=16, eos_token_id=42),
                    )
                    captured = []
                    def send(request, **kwargs):
                        captured.append(json.loads(request.data))
                        return io.BytesIO(json.dumps({"response": raw, "thinking": "PRIVATE_REASONING"}).encode())
                    args.ollama_url, args.ollama_model = "http://fixture", "unchanged-model"
                    with patch.dict(sys.modules, {"openvino_genai": sdk}), \
                         patch.object(summary, "build_prompt_from_text", return_value="unchanged prompt"), \
                         patch.object(runner.urllib.request, "urlopen", side_effect=send), \
                         patch.object(sys, "stdout", output):
                        result = summary.generate_summary_text("unchanged", "fixture", args, backend, pipe)
                    self.assertEqual(bool(result[0]), expected)
                    self.assertNotIn("PRIVATE_REASONING", output.getvalue())
                    if backend == "openvino":
                        for call in pipe.generate.call_args_list:
                            self.assertEqual(call.kwargs, {})
                            self.assertEqual(call.args[1].max_length, size_max)
                            self.assertEqual(call.args[1].max_new_tokens, size_max)
                    else:
                        self.assertTrue(captured)
                        self.assertTrue(all(body["options"]["num_predict"] == -1 for body in captured))
                        self.assertTrue(all("think" not in body for body in captured))

    def test_wrapper_commands_and_payloads_ignore_retired_output_caps(self):
        import npc_harness as harness
        import prompt_playground as playground
        args = argparse.Namespace(python_path="fixture-python", runner_path="fixture-runner",
                                  backend="api", max_tokens=1,
                                  log_file="", api_provider="openai", api_model="unchanged-model",
                                  api_key_env="", temperature=.6, top_p=.9, repetition_penalty=1.)
        for module, operation, request_id in (
            (harness, lambda: harness.run_runner_request(args, "unchanged", "snapshot", "wrapper"), "wrapper"),
            (playground, lambda: playground.run_runner("fixture-python", "fixture-runner", "", "CPU",
                                                     False, "", "", "unchanged", "snapshot", 1,
                                                     True, "", "openai", "unchanged-model"), "playground_1"),
        ):
            with self.subTest(wrapper=module.__name__):
                incoming = io.StringIO()
                proc = SimpleNamespace(stdin=incoming, stdout=io.StringIO(json.dumps({"request_id": request_id, "ok": True, "text": "Ready.|idle"}) + "\n"),
                                       stderr=io.StringIO(), poll=lambda: None, wait=unittest.mock.Mock(return_value=0), kill=unittest.mock.Mock())
                with patch.object(module.subprocess, "Popen", return_value=proc) as launch:
                    self.assertTrue(operation()["ok"])
                self.assertNotIn("--max-tokens", launch.call_args.args[0])
                sent = json.loads(incoming.getvalue().splitlines()[0])
                self.assertNotIn("max_tokens", sent)
                self.assertEqual(sent["prompt"], "unchanged")

    def test_empty_reasoning_delimiters_preserve_final_text(self):
        result = self.run_response({"response": "<think></think><|channel>thought\n<channel|>Holding.|wait_here"})
        self.assertTrue(result["ok"])
        self.assertEqual(result["text"], "Holding.|wait_here")
        self.assertEqual(runner.strip_think_tags("I think we should wait.|wait_here"), "I think we should wait.|wait_here")
        self.assertEqual(runner.strip_think_tags("A <thinker> survived.|idle"), "A <thinker> survived.|idle")
        self.assertEqual(runner.strip_think_tags("<channel|>secret|attack=a"), "")


if __name__ == "__main__":
    unittest.main()
