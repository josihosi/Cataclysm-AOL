# Set up API via any-llm

You need Python 3 and an API key from your provider. This example uses OpenAI. API usage is billed separately from ChatGPT and your provider receives dialogue and gameplay context. If you prefer to keep inference on your computer, use [Ollama](ollama.md) instead.

In a terminal, create an environment for the [any-llm SDK](https://docs.mozilla.ai/any-llm/) and set the API key for that terminal session.

**Windows PowerShell**

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install "any-llm-sdk[openai]"
.\.venv\Scripts\python.exe -c "import sys; print(sys.executable)"
$env:CATA_API_KEY = "YOUR_API_KEY"
```

**macOS and Linux**

```bash
python3 -m venv .venv
./.venv/bin/python -m pip install 'any-llm-sdk[openai]'
./.venv/bin/python -c "import sys; print(sys.executable)"
export CATA_API_KEY="YOUR_API_KEY"
```

Launch the game executable **from that same terminal** so it inherits the key. On macOS, with the working directory containing `Cataclysm.app`, run `./Cataclysm.app/Contents/MacOS/Cataclysm.sh` (adjust the app path if needed). Then open **Options → LLM**.

| Setting | Value |
| --- | --- |
| Backend | API via any-llm |
| Python executable or venv | The full Python path printed above |
| API provider | `openai` |
| API model | Start with [GPT-6 Luna](https://developers.openai.com/api/docs/models/gpt-6-luna) (`gpt-6-luna`) or a more capable Chat Completions model your API key can access |
| API key variable | `CATA_API_KEY` |

Select **Test runner**. A missing-key error usually means the game wasn’t launched from the same terminal. Put only the variable **name**, never the key itself, in the game settings. For another provider, install its SDK extra and use that provider’s name, key and model.

[Try it in game](../SETUP.md#try-it-in-game) · [Other backends](../../README.md#set-up-ai-dialogue)
