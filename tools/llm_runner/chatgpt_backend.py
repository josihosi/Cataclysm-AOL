"""Local Sign in with ChatGPT (OSS) and direct Responses API transport for CAOL."""

import base64
import contextlib
import hashlib
import hmac
import http.server
import json
import os
from pathlib import Path
import re
import secrets
import stat
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid
import webbrowser

ISSUER = "https://auth.openai.com"
AUTHORIZE = ISSUER + "/api/accounts/authorize"
TOKEN = ISSUER + "/api/accounts/oauth/token"
DISCOVERY = ISSUER + "/.well-known/openid-configuration"
RESOURCE = "https://api.openai.com/v1"
CALLBACK_PATH = "/auth/callback"
PLAN_SCOPE = "chatgpt.tokens.use.direct"
SCOPES = "openid profile email offline_access resource.invoke " + PLAN_SCOPE
LUNA = "gpt-6-luna"
# Network and abandoned-browser deadlines only; not a model generation budget.
NETWORK_TIMEOUT = 60
BROWSER_TIMEOUT = 300


class ChatGPTError(RuntimeError):
    """A fixed, safe diagnostic suitable for the game UI."""


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


_HTTP = urllib.request.build_opener(_NoRedirect())


def _request(url, *, json_body=None, form=None, token=None):
    if not (url.startswith(ISSUER + "/") or url.startswith(RESOURCE + "/")):
        raise ChatGPTError("Unexpected ChatGPT service endpoint.")
    if token and not url.startswith(RESOURCE + "/"):
        raise ChatGPTError("Unexpected ChatGPT inference endpoint.")
    headers = {"Accept": "text/event-stream" if url.endswith("/responses") else "application/json"}
    data = None
    if json_body is not None:
        headers["Content-Type"] = "application/json"
        data = json.dumps(json_body).encode("utf-8")
    if form is not None:
        headers["Content-Type"] = "application/x-www-form-urlencoded"
        data = urllib.parse.urlencode(form).encode("ascii")
    if token:
        headers["Authorization"] = "Bearer " + token
    try:
        return _HTTP.open(urllib.request.Request(url, data=data, headers=headers), timeout=NETWORK_TIMEOUT)
    except urllib.error.HTTPError as error:
        # Never pass through provider error messages/bodies: they may contain request data.
        code = None
        try:
            with error:
                body = json.loads(error.read(65536))
                code = body.get("error")
                if isinstance(code, dict):
                    code = code.get("code")
        except Exception:
            pass
        if code == "subscription_sharing_usage_limit_exceeded":
            raise ChatGPTError("ChatGPT plan usage limit reached. See ChatGPT Settings → Usage.") from None
        if error.code == 401 or code == "invalid_grant":
            raise ChatGPTError("ChatGPT session expired or was revoked. Sign in again.") from None
        if error.code == 403:
            raise ChatGPTError("ChatGPT denied this request. Check plan sharing and the selected model.") from None
        if error.code == 429:
            raise ChatGPTError("ChatGPT is rate-limiting requests. Try again later.") from None
        raise ChatGPTError(f"ChatGPT service returned HTTP {error.code}.") from None
    except (OSError, ValueError):
        raise ChatGPTError("Could not reach the ChatGPT service.") from None


def _json_request(url, **kwargs):
    try:
        with _request(url, **kwargs) as result:
            value = json.load(result)
        if isinstance(value, dict):
            return value
    except (ValueError, OSError):
        pass
    raise ChatGPTError("ChatGPT returned an invalid response.")


def _windows_protect(data, encrypt):
    """DPAPI user scope: another Windows account cannot decrypt the token record."""
    import ctypes
    from ctypes import wintypes

    class _Blob(ctypes.Structure):
        _fields_ = [("cbData", wintypes.DWORD), ("pbData", ctypes.POINTER(ctypes.c_ubyte))]

    backing = (ctypes.c_ubyte * len(data)).from_buffer_copy(data)
    source = _Blob(len(data), backing)
    result = _Blob()
    crypt = ctypes.WinDLL("crypt32", use_last_error=True)
    fn = crypt.CryptProtectData if encrypt else crypt.CryptUnprotectData
    fn.argtypes = [ctypes.POINTER(_Blob), ctypes.c_void_p, ctypes.c_void_p,
                   ctypes.c_void_p, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(_Blob)]
    fn.restype = wintypes.BOOL
    if not fn(ctypes.byref(source), None, None, None, None, 1, ctypes.byref(result)):
        raise ChatGPTError("Windows could not protect or open your local ChatGPT account record.")
    release = ctypes.WinDLL("kernel32").LocalFree
    release.argtypes = [ctypes.c_void_p]
    release.restype = ctypes.c_void_p
    try:
        return ctypes.string_at(result.pbData, result.cbData)
    finally:
        release(result.pbData)


def _profile_directory(profile):
    p = Path(profile)
    if not profile or not p.is_absolute() or p.is_symlink():
        raise ChatGPTError("ChatGPT requires a dedicated absolute local profile path.")
    p.mkdir(mode=0o700, parents=True, exist_ok=True)
    if os.name != "nt":
        info = p.stat()
        if info.st_uid != os.getuid() or stat.S_IMODE(info.st_mode) & 0o077:
            raise ChatGPTError("ChatGPT profile directory must be owned and accessible only by you.")
    return p


@contextlib.contextmanager
def _locked(profile):
    p = _profile_directory(profile)
    path = p / "session.lock"
    if path.is_symlink():
        raise ChatGPTError("Invalid local ChatGPT lock file.")
    fd = os.open(path, os.O_CREAT | os.O_RDWR | getattr(os, "O_NOFOLLOW", 0), 0o600)
    with os.fdopen(fd, "r+b", buffering=0) as lock:
        if os.name == "nt":
            import msvcrt
            msvcrt.locking(lock.fileno(), msvcrt.LK_LOCK, 1)
        else:
            import fcntl
            fcntl.flock(lock, fcntl.LOCK_EX)
        yield p
        # Closing releases OS-level locks even after errors or a terminated process.


def _read_record(path, protected=False):
    if path.is_symlink():
        raise ChatGPTError("Invalid local ChatGPT account record.")
    try:
        if os.name != "nt":
            info = path.stat()
            if info.st_uid != os.getuid() or stat.S_IMODE(info.st_mode) & 0o077:
                raise ChatGPTError("ChatGPT credentials must be owned and accessible only by you.")
        data = path.read_bytes()
    except FileNotFoundError:
        return {}
    if protected and os.name == "nt":
        data = _windows_protect(data, False)
    value = json.loads(data)
    if not isinstance(value, dict):
        raise ChatGPTError("Invalid local ChatGPT account record.")
    return value


def _write_record(path, value, protected=False):
    data = json.dumps(value, separators=(",", ":")).encode("utf-8")
    if protected and os.name == "nt":
        data = _windows_protect(data, True)
    fd, temporary = tempfile.mkstemp(prefix=".write-", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        Path(temporary).unlink(missing_ok=True)


class _Callback(http.server.BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(3)

    def log_message(self, *_):
        # The default access log includes the authorization code in the URL.
        pass

    def do_GET(self):
        parts = urllib.parse.urlsplit(self.path)
        result = urllib.parse.parse_qs(parts.query, max_num_fields=20)
        states = result.get("state", [])
        if (parts.path != CALLBACK_PATH or len(states) != 1
                or not states[0].isascii() or not hmac.compare_digest(states[0], self.server.state)):
            self.send_error(400, "Invalid sign-in callback")
            return
        self.server.callback = result
        message = b"Return to CAOL to see the result of your ChatGPT sign-in."
        self.send_response(200)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(message)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Referrer-Policy", "no-referrer")
        self.end_headers()
        self.wfile.write(message)


class _CallbackServer(http.server.HTTPServer):
    def handle_error(self, request, client_address):
        # Avoid dumping even malformed callback data or connection details.
        pass


def _b64url(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode("ascii")


def _oidc_dependency():
    try:
        import jwt
        from jwt.algorithms import RSAAlgorithm
        from cryptography.hazmat.primitives.asymmetric import rsa
    except (ImportError, AttributeError):
        raise ChatGPTError('Install PyJWT[crypto] in the Python configured for CAOL.') from None
    if not hasattr(jwt, "decode") or not RSAAlgorithm or not rsa:
        raise ChatGPTError('Install PyJWT[crypto] in the Python configured for CAOL.')
    return jwt


def _official_issuer_endpoint(value):
    parsed = urllib.parse.urlsplit(value) if isinstance(value, str) else None
    if (parsed is None or parsed.scheme != "https" or parsed.netloc != "auth.openai.com"
            or not parsed.path.startswith("/") or parsed.query or parsed.fragment):
        raise ChatGPTError("ChatGPT returned an unexpected sign-in service URL.")
    return value


def _identity(id_token, client, nonce):
    jwt = _oidc_dependency()
    try:
        discovery = _json_request(DISCOVERY)
        if discovery["issuer"] != ISSUER:
            raise ValueError
        jwks = _json_request(_official_issuer_endpoint(discovery["jwks_uri"]))
        header = jwt.get_unverified_header(id_token)
        kid = header.get("kid")
        keys = [key for key in jwks["keys"] if kid and key.get("kid") == kid
                and key.get("kty") == "RSA" and key.get("use", "sig") == "sig"
                and key.get("alg", "RS256") == "RS256"]
        if len(keys) != 1:
            raise ValueError
        claims = jwt.decode(id_token, jwt.PyJWK.from_dict(keys[0], algorithm="RS256").key,
                            algorithms=["RS256"], issuer=ISSUER, audience=client,
                            options={"require": ["iss", "aud", "exp", "sub", "nonce"]})
        if claims["nonce"] != nonce or not isinstance(claims["sub"], str) or not claims["sub"]:
            raise ValueError
        if ("azp" in claims or isinstance(claims["aud"], list) and len(claims["aud"]) != 1):
            if claims.get("azp") != client:
                raise ValueError
        return claims
    except Exception:
        raise ChatGPTError("Could not verify the ChatGPT sign-in identity.") from None


def _token_record(response, *, existing=None):
    existing = existing or {}
    scope = response.get("scope", existing.get("scope", ""))
    if not isinstance(scope, str):
        raise ChatGPTError("ChatGPT returned invalid permissions.")
    result = {"scope": scope}
    if PLAN_SCOPE not in scope.split() or "resource.invoke" not in scope.split():
        return result  # Identity alone is not consent to use the plan.
    access = response.get("access_token")
    refresh = response.get("refresh_token")
    expires = response.get("expires_in")
    if (not isinstance(access, str) or not access or not isinstance(refresh, str) or not refresh
            or not isinstance(expires, int) or isinstance(expires, bool) or expires <= 0
            or str(response.get("token_type", "")).lower() != "bearer"):
        raise ChatGPTError("ChatGPT returned an invalid renewable session. Sign in again.")
    result.update(access_token=access, refresh_token=refresh, expires_at=time.time() + expires)
    return result


def sign_in(profile):
    _oidc_dependency()  # No browser before dependency preflight.
    with _locked(profile) as p:
        host_file = p / "host.json"
        host = _read_record(host_file).get("id")
        if not host:
            host = "urn:uuid:" + str(uuid.uuid4())
            _write_record(host_file, {"id": host})
        previous = _read_record(p / "account.json", protected=True)
    state, nonce, verifier = (secrets.token_urlsafe(32) for _ in range(3))
    saved_client = previous.get("client_id")
    with _CallbackServer(("127.0.0.1", 0), _Callback) as server:
        server.state = state
        server.callback = None
        server.timeout = 1
        redirect = f"http://127.0.0.1:{server.server_port}{CALLBACK_PATH}"
        params = dict(client_id=saved_client or "dynamic_agent_client", ext_agent_host_id=host,
                      response_type="code", redirect_uri=redirect, scope=SCOPES, resource=RESOURCE,
                      state=state, nonce=nonce, code_challenge_method="S256",
                      code_challenge=_b64url(hashlib.sha256(verifier.encode("ascii")).digest()))
        if not saved_client:
            params["agent_name_hint"] = "Cataclysm: Arsenic and Old Lace"
        elif previous.get("id_token"):
            params["id_token_hint"] = previous["id_token"]
        if not webbrowser.open(AUTHORIZE + "?" + urllib.parse.urlencode(params), new=2):
            raise ChatGPTError("Could not open your browser for ChatGPT sign-in.")
        deadline = time.monotonic() + BROWSER_TIMEOUT
        while server.callback is None and time.monotonic() < deadline:
            server.handle_request()
        callback = server.callback
    if not callback:
        raise ChatGPTError("No sign-in response from the browser. Try Continue with ChatGPT again.")
    if "error" in callback:
        raise ChatGPTError("ChatGPT authorization was canceled or denied.")
    codes, clients = callback.get("code", []), callback.get("client_id", [])
    client = clients[0] if len(clients) == 1 else saved_client
    if (len(codes) != 1 or len(clients) > 1 or not isinstance(client, str)
            or not re.fullmatch(r"oaiapp_[A-Za-z0-9_-]+", client)
            or saved_client and saved_client != client):
        raise ChatGPTError("ChatGPT did not return a valid sign-in registration.")
    tokens = _json_request(TOKEN, form=dict(grant_type="authorization_code", client_id=client,
                                          code=codes[0], code_verifier=verifier, redirect_uri=redirect,
                                          resource=RESOURCE))
    identity = _identity(tokens.get("id_token"), client, nonce)
    if previous.get("subject", identity["sub"]) != identity["sub"]:
        raise ChatGPTError("ChatGPT returned a different account. The previous account was kept.")
    email = identity.get("email")
    label = "ChatGPT account"
    if identity.get("email_verified") is True and isinstance(email, str):
        local, at, domain = email.partition("@")
        if at and local and "\n" not in domain and "\r" not in domain:
            label = local[0] + "•••@" + domain
    current = dict(client_id=client, subject=identity["sub"], id_token=tokens["id_token"],
                   account_label=label, **_token_record(tokens))
    with _locked(profile) as p:
        live = _read_record(p / "account.json", protected=True)
        if live.get("client_id") != saved_client or live.get("id_token") != previous.get("id_token"):
            raise ChatGPTError("Your ChatGPT account changed during sign-in. Please try again.")
        _write_record(p / "account.json", current, protected=True)


def sign_out(profile):
    with _locked(profile) as p:
        path = p / "account.json"
        current = _read_record(path, protected=True)
        unconfirmed = False
        refresh = current.get("refresh_token")
        if refresh:
            try:
                meta = _json_request(DISCOVERY)
                uri = _official_issuer_endpoint(meta.get("revocation_endpoint"))
                with _request(uri, form=dict(token=refresh, token_type_hint="refresh_token",
                                             client_id=current["client_id"])):
                    pass
            except ChatGPTError:
                unconfirmed = True
        if current:
            _write_record(path, {key: current[key] for key in ("client_id", "subject")}, protected=True)
        return ({"warning": "Signed out locally. Confirm revocation in ChatGPT Settings → Usage."}
                if unconfirmed else {})


def _access_token(profile, *, with_label=False):
    def result(current):
        token = current["access_token"]
        return (token, current.get("account_label", "ChatGPT account")) if with_label else token
    with _locked(profile) as p:
        path = p / "account.json"
        current = _read_record(path, protected=True)
        if not current.get("scope"):
            raise ChatGPTError("Sign in with ChatGPT in Options → LLM first.")
        if PLAN_SCOPE not in current["scope"].split() or not current.get("access_token"):
            raise ChatGPTError("ChatGPT plan usage was not granted. Enable it when authorizing CAOL.")
        if current["expires_at"] > time.time() + 30:
            return result(current)
        tokens = _json_request(TOKEN, form=dict(grant_type="refresh_token", client_id=current["client_id"],
                                              refresh_token=current["refresh_token"], resource=RESOURCE))
        replacements = _token_record(tokens, existing=current)
        for key in ("access_token", "refresh_token", "expires_at", "scope"):
            current.pop(key, None)
        current.update(replacements)
        _write_record(path, current, protected=True)
        if "access_token" not in current:
            raise ChatGPTError("ChatGPT plan usage is no longer available. Sign in again.")
        return result(current)


def catalog(profile, preferred=""):
    token, label = _access_token(profile, with_label=True)
    result = _json_request(RESOURCE + "/models", token=token)
    raw = result.get("models")
    if not isinstance(raw, list):
        raise ChatGPTError("ChatGPT did not return a model catalog.")
    choices = []
    seen = set()
    for entry in raw:
        if not isinstance(entry, dict) or entry.get("visibility") != "list":
            continue
        slug, name = entry.get("slug"), entry.get("display_name")
        if (not isinstance(slug, str) or not isinstance(name, str) or not name.strip()
                or not re.fullmatch(r"[a-zA-Z0-9._:-]+", slug) or slug in seen):
            continue
        choices.append({"slug": slug, "display_name": name})
        seen.add(slug)
    if not choices:
        raise ChatGPTError("No models are available for this ChatGPT account.")
    luna = LUNA if LUNA in seen else next((m["slug"] for m in choices if
                                          re.search(r"\bluna\b", m["display_name"], re.I)), "")
    selected = preferred if preferred in seen else luna
    return {"models": choices, "selected": selected, "account_label": label}


def _sse_text(stream):
    pending = []
    deltas = []
    for line in stream:
        line = line.decode("utf-8").rstrip("\r\n")
        if line.startswith("data:"):
            pending.append(line[5:].lstrip(" "))
            continue
        if line or not pending:
            continue
        raw = "\n".join(pending)
        pending.clear()
        if raw == "[DONE]":
            break
        event = json.loads(raw)
        kind = event.get("type")
        if kind == "response.output_text.delta" and isinstance(event.get("delta"), str):
            deltas.append(event["delta"])
        elif kind in ("response.failed", "response.incomplete", "error"):
            raise ChatGPTError("ChatGPT did not complete the dialogue response.")
        elif kind == "response.completed":
            response = event.get("response") or {}
            if response.get("status", "completed") != "completed":
                raise ChatGPTError("ChatGPT did not complete the dialogue response.")
            final = "".join(part["text"] for item in response.get("output", [])
                            if item.get("type") == "message" for part in item.get("content", [])
                            if part.get("type") == "output_text" and isinstance(part.get("text"), str))
            return final or "".join(deltas)
    raise ChatGPTError("ChatGPT stream ended before the dialogue response completed.")


def complete(profile, model, prompt, messages=None):
    if not model:
        # The account-specific catalog, not a guess, can supply Luna by default.
        model = catalog(profile)["selected"]
    if not model:
        raise ChatGPTError("Choose a ChatGPT model in Options → LLM.")
    context = [{"role": "developer" if m["role"] == "system" else m["role"], "content": m["content"]}
               for m in (messages or [{"role": "user", "content": prompt}])]
    request = dict(model=model, input=context, stream=True, store=False)
    try:
        with _request(RESOURCE + "/responses", json_body=request, token=_access_token(profile)) as stream:
            value = _sse_text(stream)
        if not value.strip():
            raise ChatGPTError("ChatGPT returned no usable dialogue.")
        return value
    except (OSError, ValueError, AttributeError, TypeError):
        raise ChatGPTError("Could not read the ChatGPT dialogue response.") from None
