# Set up Ollama (local AI)

You need Ollama and Python 3. You don’t need an API key or extra Python packages.

1. [Install Ollama](https://docs.ollama.com/quickstart) and make sure it’s running. If it isn’t, start `ollama serve` in a separate terminal.
2. Download a model: `ollama pull qwen2.5:3b`. If you already have a model, use its exact tag from `ollama list`.
3. Start C-AOL and open **Options → LLM**.

| Setting | Value |
| --- | --- |
| Backend | Ollama |
| Ollama server URL | `http://127.0.0.1:11434` for Ollama on this computer |
| Ollama model tag | `qwen2.5:3b` or the tag you downloaded |
| Python executable or venv | Leave blank to use Python from PATH, or enter its full path |

Select **Test runner**. If it fails, check that Ollama is running and `ollama list` shows the exact model tag. If C-AOL can’t find Python, run `python -c "import sys; print(sys.executable)"` (or use `python3`) and paste the printed path into the Python field.

[Try it in game](../SETUP.md#try-it-in-game) · [Other backends](../../README.md#set-up-ai-dialogue)
