# Sign in with ChatGPT

This backend sends NPC dialogue and the gameplay context needed to answer it to OpenAI. It uses the allowance of an eligible ChatGPT plan after you opt in, not an OpenAI API key. To keep dialogue on your machine, use [Ollama](ollama.md) or [OpenVINO](openvino.md).

Use the Python interpreter configured in **Options → LLM**. Install its token-validation dependency before the first sign-in:

```sh
python -m pip install "PyJWT[crypto]"
```

On Windows, use `py -m pip` if that is how you launch the same Python installation. If you selected a virtual environment in the game, use that environment’s Python.

1. Open **Options → LLM** and set **Backend** to **Sign in with ChatGPT**.
2. Select **Sign in** and press **Enter**. In the browser, choose your ChatGPT account and approve plan usage for C-AOL.
3. Pick a **Model** from the list returned for that account. **GPT-6 Luna** is preferred when available.
4. Select **Test runner** and press **Enter** to send a short test request. Then try a radio conversation in game.

This first version supports one ChatGPT registration per local game profile. Sign out in **Options → LLM** to disconnect its current session.

Signing in alone doesn't grant plan usage. If you decline that permission, or reach a plan limit, C-AOL won't silently switch to a billed API request. You can deliberately select another backend in **Options → LLM**. To revoke access, see [Using your ChatGPT plan in other apps and sites](https://help.openai.com/en/articles/20001542-using-your-chatgpt-plan-in-other-apps-and-sites).

[Other backends](../../README.md#set-up-ai-dialogue)
