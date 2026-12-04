# Set up OpenVINO (local AI)

Use this if you already have an OpenVINO setup or want to run a compatible exported model locally. For the simplest local setup, start with [Ollama](ollama.md).

**Recommended on compatible hardware: [Gemma 4 12B Instruct, INT4 OpenVINO export](https://huggingface.co/shameez/gemma-4-12B-it-int4-ov).** This is a community conversion of Google’s Gemma model, not an Ollama tag. The export’s model card calls for OpenVINO GenAI 2026.4 or newer. Point the game at the downloaded export folder and run **Test runner** before playing.

1. Follow the [OpenVINO GenAI installation guide](https://openvinotoolkit.github.io/openvino.genai/docs/getting-started/installation/) for your platform. If your Python environment supports the package, install `openvino-genai` in it.
2. Download or export a compatible text-generation model. See [OpenVINO’s supported models](https://openvinotoolkit.github.io/openvino.genai/docs/supported-models/). You need the exported model **folder**, including tokenizer files, not a model name or an Ollama tag.
3. In that Python environment run `python -c "import sys; print(sys.executable)"`, then open **Options → LLM** in C-AOL.

| Setting | Value |
| --- | --- |
| Backend | OpenVINO |
| Python executable or venv | The full Python path printed above |
| OpenVINO model folder | The folder containing the exported model and tokenizer |
| OpenVINO device | `AUTO` to start |
| Require NPU | Off unless you specifically want to require an available NPU |

Select **Test runner**. If it fails, check that the configured interpreter can import `openvino_genai` and that the model folder contains the full export. Try `CPU` to help distinguish an accelerator issue from a model or Python setup issue.

[Try it in game](../SETUP.md#try-it-in-game) · [Other backends](../../README.md#set-up-ai-dialogue)
