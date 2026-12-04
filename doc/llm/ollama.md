# Set up Ollama (local AI)

You need Ollama and Python 3. You don’t need an API key or extra Python packages.

**Recommended if your machine can run it: [Gemma 4 12B](https://ollama.com/library/gemma4:12b-it-qat).** In our playtests it was good at staying in character, but it sometimes missed or misread a game action. Local AI is still uneven. We’d love to try models tuned for roleplay and a small set of game actions.

1. [Install Ollama](https://docs.ollama.com/quickstart) and make sure it’s running. If it isn’t, start `ollama serve` in a separate terminal.
2. Download the recommended model: `ollama pull gemma4:12b-it-qat`. If you need a smaller model, try `ollama pull qwen2.5:3b`. If you already have a model, use its exact tag from `ollama list`.
3. Start C-AOL and open **Options → LLM**.

| Setting | Value |
| --- | --- |
| Backend | Ollama |
| Ollama server URL | `http://127.0.0.1:11434` for Ollama on this computer |
| Ollama model tag | `gemma4:12b-it-qat` or the tag you downloaded |
| Python executable or venv | Leave blank to use Python from PATH, or enter its full path |

Select **Test runner**. If it fails, check that Ollama is running and `ollama list` shows the exact model tag. If C-AOL can’t find Python, run `python -c "import sys; print(sys.executable)"` (or use `python3`) and paste the printed path into the Python field.

[Try it in game](../SETUP.md#try-it-in-game) · [Other backends](../../README.md#set-up-ai-dialogue)
