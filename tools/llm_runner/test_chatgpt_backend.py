"""Network-free ChatGPT plan backend tests, including the runner and loopback."""
import argparse
import base64
import hashlib
import io
import json
import os
from pathlib import Path
import tempfile
import threading
import time
import unittest
from unittest.mock import patch
import urllib.error
import urllib.parse
import urllib.request

import chatgpt_backend as backend
import runner


def token_reply(**overrides):
    return dict(dict(access_token="fake-access", refresh_token="fake-refresh",
                     id_token="fake-identity", token_type="Bearer", expires_in=3600,
                     scope=backend.SCOPES), **overrides)


def sse(*events):
    return io.BytesIO("".join("data: " + json.dumps(event) + "\r\n\r\n"
                              for event in events).encode())


class ChatGPTPlanTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.profile = str(Path(self.temp.name) / "chatgpt-sign-in")

    def test_browser_callback_checks_state_and_exchanges_issued_client_with_pkce(self):
        requested = {}
        visited = []

        def browser(url, new):
            parts = urllib.parse.urlsplit(url)
            self.assertEqual(parts.hostname, "auth.openai.com")
            requested.update((key, vals[0]) for key, vals in urllib.parse.parse_qs(parts.query).items())
            redirect = requested["redirect_uri"]

            def callback():
                for state in ("bogus", requested["state"]):
                    try:
                        with urllib.request.urlopen(redirect + "?" + urllib.parse.urlencode(
                            dict(state=state, code="fake-code", client_id="oaiapp_fixture")
                        ), timeout=2) as reply:
                            visited.append(reply.status)
                    except urllib.error.HTTPError as error:
                        with error:
                            visited.append(error.code)
            callback_thread = threading.Thread(target=callback, daemon=True)
            self.addCleanup(callback_thread.join, 2)
            callback_thread.start()
            return True

        with patch.object(backend, "_oidc_dependency"), patch.object(backend.webbrowser, "open", browser), \
                patch.object(backend, "_json_request", return_value=token_reply()) as exchange, \
                patch.object(backend, "_identity", return_value={"sub": "u"}) as validate:
            backend.sign_in(self.profile)
        self.assertEqual(visited, [400, 200])
        self.assertEqual(requested["client_id"], "dynamic_agent_client")
        self.assertIn(backend.PLAN_SCOPE, requested["scope"].split())
        self.assertTrue(requested["redirect_uri"].startswith("http://127.0.0.1:"))
        exchange.assert_called_once()
        token_url, = exchange.call_args.args
        self.assertEqual(token_url, backend.TOKEN)
        form = exchange.call_args.kwargs["form"]
        self.assertEqual(form["client_id"], "oaiapp_fixture")
        self.assertEqual(form["redirect_uri"], requested["redirect_uri"])
        challenge = base64.urlsafe_b64encode(hashlib.sha256(form["code_verifier"].encode()).digest())
        self.assertEqual(challenge.rstrip(b"=").decode(), requested["code_challenge"])
        validate.assert_called_once_with("fake-identity", "oaiapp_fixture", requested["nonce"])
        self.assertEqual(backend._access_token(self.profile), "fake-access")
        if os.name != "nt":
            self.assertEqual((Path(self.profile) / "account.json").stat().st_mode & 0o777, 0o600)
        else:
            self.assertNotIn(b"fake-access", (Path(self.profile) / "account.json").read_bytes())

    def test_id_token_is_cryptographically_verified_when_jwt_is_available(self):
        try:
            import jwt
            from cryptography.hazmat.primitives.asymmetric import rsa
        except ImportError:
            self.skipTest("PyJWT[crypto] not installed in this test Python")
        key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        client, nonce = "oaiapp_fixture", "expected-nonce"
        claims = dict(iss=backend.ISSUER, aud=client, sub="user", nonce=nonce, exp=time.time() + 60)
        token = jwt.encode(claims, key, algorithm="RS256", headers={"kid": "fixture"})
        jwk = json.loads(jwt.algorithms.RSAAlgorithm.to_jwk(key.public_key()))
        jwk.update(kid="fixture", alg="RS256", use="sig")
        jwks = backend.ISSUER + "/.well-known/jwks.json"

        def fake_json(url):
            return {"issuer": backend.ISSUER, "jwks_uri": jwks} if url == backend.DISCOVERY else {"keys": [jwk]}
        with patch.object(backend, "_json_request", side_effect=fake_json):
            self.assertEqual(backend._identity(token, client, nonce)["sub"], "user")
            for bad_client, bad_nonce in ((client, "bad"), ("oaiapp_other", nonce)):
                with self.assertRaises(backend.ChatGPTError):
                    backend._identity(token, bad_client, bad_nonce)
            bad = jwt.encode(claims, "incorrect-key-32-0-0-0-0-0-0-0-0", algorithm="HS256",
                             headers={"kid": "fixture"})
            with self.assertRaises(backend.ChatGPTError):
                backend._identity(bad, client, nonce)

    def test_identity_only_does_not_authorize_nor_save_access_token(self):
        record = backend._token_record(token_reply(scope="openid profile email"))
        self.assertNotIn("access_token", record)
        with backend._locked(self.profile) as p:
            backend._write_record(p / "account.json", record, protected=True)
        with patch.object(backend, "_json_request") as call:
            with self.assertRaisesRegex(backend.ChatGPTError, "not granted"):
                backend.catalog(self.profile)
        call.assert_not_called()

    def test_refresh_rotates_credentials_using_issued_client(self):
        current = dict(backend._token_record(token_reply()), client_id="oaiapp_fixture", subject="u")
        current["expires_at"] = 0
        with backend._locked(self.profile) as p:
            backend._write_record(p / "account.json", current, protected=True)
        renewed = token_reply(access_token="new", refresh_token="rotated")
        renewed.pop("scope")
        with patch.object(backend, "_json_request", return_value=renewed) as call:
            self.assertEqual(backend._access_token(self.profile), "new")
            self.assertEqual(backend._access_token(self.profile), "new")
        call.assert_called_once_with(backend.TOKEN, form=dict(
            grant_type="refresh_token", client_id="oaiapp_fixture",
            refresh_token="fake-refresh", resource=backend.RESOURCE))
        self.assertEqual(backend._read_record(Path(self.profile) / "account.json", protected=True)[
            "refresh_token"], "rotated")

    def test_sign_out_revokes_session_and_preserves_registration(self):
        current = dict(backend._token_record(token_reply()), client_id="oaiapp_fixture", subject="u")
        with backend._locked(self.profile) as p:
            backend._write_record(p / "account.json", current, protected=True)
        revoke = backend.ISSUER + "/oauth/revoke"
        with patch.object(backend, "_json_request", return_value={"revocation_endpoint": revoke}), \
                patch.object(backend, "_request", return_value=io.BytesIO()) as transport:
            self.assertEqual(backend.sign_out(self.profile), {})
        transport.assert_called_once_with(revoke, form=dict(
            token="fake-refresh", token_type_hint="refresh_token", client_id="oaiapp_fixture"))
        self.assertEqual(backend._read_record(Path(self.profile) / "account.json", protected=True),
                         {"client_id": "oaiapp_fixture", "subject": "u"})

    def test_different_verified_identity_does_not_replace_saved_registration(self):
        current = dict(backend._token_record(token_reply()), client_id="oaiapp_fixture", subject="u",
                       id_token="retained-id-token")
        with backend._locked(self.profile) as p:
            backend._write_record(p / "account.json", current, protected=True)
        watched = {}

        class FakeCallbackServer:
            server_port = 3456

            def __enter__(self):
                return self

            def __exit__(self, *exc):
                return False

            def handle_request(self):
                self.callback = {"code": ["fake-code"]}

        def browser(url, new):
            watched.update(urllib.parse.parse_qs(urllib.parse.urlsplit(url).query))
            return True

        with patch.object(backend, "_oidc_dependency"), \
                patch.object(backend.webbrowser, "open", browser), \
                patch.object(backend, "_CallbackServer", return_value=FakeCallbackServer()), \
                patch.object(backend, "_json_request", return_value=token_reply()), \
                patch.object(backend, "_identity", return_value={"sub": "stranger"}):
            with self.assertRaisesRegex(backend.ChatGPTError, "different account"):
                backend.sign_in(self.profile)
        self.assertEqual(watched["client_id"], ["oaiapp_fixture"])
        self.assertEqual(watched["id_token_hint"], ["retained-id-token"])
        self.assertNotIn("agent_name_hint", watched)
        self.assertEqual(backend._read_record(Path(self.profile) / "account.json", protected=True), current)

    def test_catalog_uses_account_and_only_displayable_models(self):
        sample = {"models": [
            {"slug": "sol", "display_name": "Sol", "visibility": "list"},
            {"slug": "gpt-6-luna", "display_name": "GPT-6 Luna", "visibility": "list"},
            {"slug": "internal", "display_name": "Internal", "visibility": "hide"},
        ]}
        with patch.object(backend, "_access_token", return_value=("fake-access", "Account")), \
                patch.object(backend, "_json_request", return_value=sample) as call:
            result = backend.catalog(self.profile)
            self.assertEqual(result["selected"], "gpt-6-luna")
            self.assertEqual([m["slug"] for m in result["models"]], ["sol", "gpt-6-luna"])
            call.assert_called_once_with(backend.RESOURCE + "/models", token="fake-access")
            self.assertEqual(backend.catalog(self.profile, preferred="sol")["selected"], "sol")
            sample["models"].pop(1)
            self.assertEqual(backend.catalog(self.profile)["selected"], "")

    def test_inference_preserves_turns_and_never_uses_unfinished_output(self):
        turns = [{"role": "system", "content": "Use the game action notation."},
                 {"role": "user", "content": "Call for help."},
                 {"role": "assistant", "content": "Who is this?"},
                 {"role": "user", "content": "It's Dean."}]
        delta = {"type": "response.output_text.delta", "delta": "[wait"}
        done = {"type": "response.completed", "response": {"status": "completed", "output": [
            {"type": "message", "content": [{"type": "output_text", "text": "[wait]"}]},
        ]}}
        with patch.object(backend, "_access_token", return_value="fake-access"), \
                patch.object(backend, "_request", return_value=sse(delta, done)) as request:
            self.assertEqual(backend.complete(self.profile, "gpt-6-luna", "fallback", turns), "[wait]")
            request.assert_called_once_with(backend.RESOURCE + "/responses", token="fake-access",
                json_body=dict(model="gpt-6-luna", store=False, stream=True,
                               input=[dict(turns[0], role="developer"), *turns[1:]]))
        with self.assertRaisesRegex(backend.ChatGPTError, "before.*completed"):
            backend._sse_text(sse(delta))

    def test_runner_setup_json_and_text_work_without_exposing_credentials(self):
        args = argparse.Namespace(chatgpt_profile=self.profile, chatgpt_model="gpt-6-luna", self_test=False)
        incoming = "\n".join(map(json.dumps, [
            {"request_id": "chatgpt_sign_in"}, {"request_id": "chatgpt_list_models"},
            {"request_id": "radio", "prompt": "Hello."},
            {"request_id": "chatgpt_sign_out"}, {"request_id": "stop", "command": "shutdown"},
        ]))
        outgoing = io.StringIO()
        catalog = {"models": [{"slug": "gpt-6-luna", "display_name": "Luna"}],
                   "selected": "gpt-6-luna", "account_label": "G•••@example.com"}
        log = io.StringIO()
        with patch.object(backend, "sign_in") as login, patch.object(backend, "catalog", return_value=catalog), \
                patch.object(backend, "sign_out", return_value={}), \
                patch.object(backend, "complete", return_value="All clear. [wait]"), \
                patch.object(runner.sys, "stdin", io.StringIO(incoming)), \
                patch.object(runner.sys, "stdout", outgoing):
            self.assertEqual(runner.run_chatgpt_mode(args, log), 0)
        login.assert_called_once_with(self.profile)
        payload = [json.loads(line) for line in outgoing.getvalue().splitlines()]
        self.assertTrue(all(result["ok"] for result in payload))
        self.assertEqual(payload[0]["selected"], "gpt-6-luna")
        self.assertEqual(payload[2]["text"], "All clear. [wait]")
        self.assertNotIn("example.com", log.getvalue())
        self.assertNotIn("chatgpt_sign_in", log.getvalue())
        self.assertNotIn("chatgpt_sign_out", log.getvalue())


if __name__ == "__main__":
    unittest.main()
