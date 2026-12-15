# In-person NPC dialogue

Use **Chat** and select a nearby generated survivor. Eligible followers, guards and camp residents open directly in conversation. Type a sentence and press Enter. Escape closes a draft review first, then the conversation. **All choices** or `options` returns to the current native topic. Named and scripted characters retain authored dialogue.

The action row follows native availability. F2 gives an item to use, F3 gives it to carry, F4 opens trade, F5 opens orders, F6 opens more actions, F7 shows all choices and F8 reviews existing promises. F9 confirms an explicit proposal. These defaults can be rebound. Opening a picker requires no inference. Backing out leaves the decision unspent.

* `Can we trade?` shows the reply and opens barter. Closing barter returns to this conversation.
* `Any work?` can bring up a job. Ask follow-up questions while **Accept quest** is visible. Click that button or type exactly `accept quest` to take the job. `Accept quest?` is a question. Type `decline quest` to dismiss the offer. On a later visit, `report` opens the native mission inquiry.
* `Join me` opens the negotiation. Answer a concern in your own words. A reply such as `Who takes second watch?|recruit|protect|+4` proposes the existing protection argument. The game adds the signed integer (−8 through +8) to that response's trial difficulty before the ordinary chance calculation and cap. The player sees the resulting chance before spending the attempt. Need, friendship and pressure use their own responses. A second copy of the same pitch in the same discussion keeps the original proposal.
* A wary or aggressive survivor can consider reassurance or refusal. Confirm before the trial. A model cannot surrender for the player. A progress report, admission or completion claim goes through the assigned mission's current dialogue, including any lie trial. A model never sees an undisclosed failure flag.
* `I'll bring you a puffer jacket by sunset tomorrow.` offers a concrete delivery. The exact item, quantity and time appear for review. Try `Instead, I'll bring you two puffer jackets by noon tomorrow.` to revise an open agreement. Only a newly confirmed revision changes the deadline. Check **Missions → Active → Promises** away from the recipient. Deliver beside them through **Promises**. A successful gift for use can also count. Carrying and barter give no credit. The instant of the deadline counts. A missed commitment costs one trust, and late delivery preserves that history. A first on-time fulfillment for those goods earns one trust.
* With a single open delivery you can ask `Will you let me out of my promise?` The other person can decline. An explicit waiver requires your confirmation and never counts as delivery.
* A two-way radio check-in is available with **r** in **Followers** when contact is possible. Range, hearing and identity limit who remembers a line. Each person has a shared history across roles. Private local history stays separate from hosted history.
* `Tell me your story` can open a conditioned background branch. The native dialogue owns its checks, payments and rewards.

## Providers and privacy

Select a backend under **Options → LLM**. Each turn uses the current selection. Changes during generation discard the old answer. The same final speech and optional intent go through one game-side validator on every provider. Installed local Ollama models can preview speech. Other providers can complete a turn in one response. A failed request restores native choices.

Full in-person conversation uses a long actor card. The short runtime summary lookup is skipped for this UI. Story NPCs keep their native dialogue.

Private background records live under the selected user directory in `npc_actor_cards/`. Name each JSON file or symlink after its eligible BGSS topic, with a `.json` extension. The record needs the topic in its `topics` array and the actor direction in its `long` string. Keep these records outside distributed game data and fixtures. A missing, blank or mismatched long record falls back to a complete CAOL original. The short field is never used here.

Local OpenVINO directories and verified local Ollama models can use the private card. API, Sign in with ChatGPT and remote Ollama use [long CAOL originals](../../src/npc_chat_cards.cpp). The saved NPC ID selects a history and a personal memory. Existing actors keep their kitchen, radio play or repair table background. These cards are written independently of local source material. Keep private text and any derivatives out of this catalog.

Hosted requests include current gameplay facts, the player's current text and the hosted history for this player and NPC. Avoid typing private material on a hosted backend. Native dialogue and local turns stay in the local history. Each history has its own recap. Completed game events such as accepting a job can be recorded in both.

## Reading an in-person prompt

Edit [in-person sections](../../data/llm_prompts/in_person/) for the wording of acting directions, ordinary quest conversation, tense encounters and optional context. See the [template guide](../../data/llm_prompts/README.txt) for profile overrides and the other situations. The game supplies only eligible facts and constructs the action list from the current encounter.

The runner request has two views of the same turn. The readable `prompt` labels dialogue with the player and actor names. The adapters use `messages` with separate `user` and `assistant` turns. Sign in with ChatGPT maps the opening `system` role to `developer`. The newest player line comes last. Keep the text view private whenever the request contains a local card or local history. The game does not log in-person prompts to the radio debug log.

The actor card and current facts precede two north-up maps. Read each grid with the legend immediately below it. The local grid shows the actor at `|` and the overmap uses `@`. Quest recollections describe eligible work. Confirmed events come from the game. Earlier recollections and speech can include claims or unfulfilled promises.

The in-person possessions section contains only the wielded item's base name and whether the NPC has bandaging supplies. The latter comes from `npc::has_healing_options().bandage`. It says nothing about willingness, skill or treatment of a particular patient. The actor has no stock list. Ask to browse goods to open native barter after the reply. A question about one item carries no authority to promise it or transfer it.

## Windows regression checks

Run from the checkout root with the UCRT64 compiler on PATH and a tiles test executable. The helper builds a tiny launcher for Windows because CreateProcess cannot run a Python shebang. Supply the executable path after the script name.

```powershell
python -B tools/llm_runner/check_npc_chat_windows.py tests/cata_test.exe
```

The optional hidden `[npc_speech_live]` case uses a newly generated survivor. Run it separately with `CAOL_SPEECH_LIVE=api` for gpt-6-luna or `CAOL_SPEECH_LIVE=ollama` for gemma4:12b-it-qat. Set `CAOL_SPEECH_PYTHON` to the runner environment and use a disposable test user directory. The API case uses the existing CATA_API_KEY environment variable and makes four real requests. It checks the provider's proposed actions. A character can decline or ask for clarification, so examine unexpected replies before changing rules.

## Mac regression checks

Run from the checkout root with a built tiles test binary.

```sh
tools/llm_runner/check_npc_chat.sh tests/.build/chat/cata_test
```

The script uses temporary user directories, the software renderer and a fresh process for each game fixture. The provider test changes Ollama → API → OpenVINO → ChatGPT inside one conversation. It checks ordinary speech, a model-proposed offer and explicit assignment on each adapter. It also checks cancellation, stale replies and private marker exclusion from both hosted compaction and reply inputs, including a remote Ollama endpoint.

The synthetic transport in `tests/npc_chat_providers.py` runs the production runner with stand-ins for HTTP, any-llm, OpenVINO and the ChatGPT account and response transport. These checks do not verify installed models, account access or the quality of generated dialogue. For a live check, use **Test runner** for the selected provider, then try ordinary conversation and a permitted action in the game.

The controls test exercises Shift+Enter, Enter, scrolling, draft disposal, `options`, declining and accepting work, and `report` on a later visit. The provider test also forces a model switch during a preview and checks which model receives the next turn. It injects a synthetic private actor card into an empty test profile.

The regular suite also covers questions and refusals, selection among multiple jobs, eligibility changes during inference, private offer text, location visibility, hand-in readiness and settled missions. The game binds the spoken offer, button and native assignment to the same mission. Hosted actors can describe reviewed objectives using CAOL-original motivations. Other offers retain the local native description. Never add native prose, scripts, outcomes or guessed targets to the public facts.

To run the saved Robin job with Luna, use the following command in a shell with the configured API environment. It uses live account quota. It clones the save into a temporary profile without private cards and writes native frames to `.userdata/npc-chat/experience/quests/`. Check the speech against the actual single-item objective with no known location. The test verifies assignment state independently of the wording.

```sh
tools/llm_runner/check_crossroads.sh api quest
```

## Live Crossroads check on the Mac

The prepared profile and its saves, local cards, model files and account permissions live outside Git under `.userdata/npc-chat/`. Open `Play Crossroads.command` there and use Chat. Robin Brook is east of Casey. Morgan Bell is west and keeps the normal follower menu. Ask Robin what your call sign was, then try asking to look through the things they would swap. A cold local model can take several minutes to answer.

For the hosted version, start `Play Crossroads with Luna.command` from a shell with the configured CAOL API environment. It uses a separate options file for this save. The default launcher keeps the local model selection.

For an automated replay, close that game first. Run one of these commands from the checkout. Each uses the existing profile and its configured provider, so hosted runs can use account quota.

```sh
tools/llm_runner/check_crossroads.sh api
tools/llm_runner/check_crossroads.sh ollama
tools/llm_runner/check_crossroads.sh openvino
tools/llm_runner/check_crossroads.sh chatgpt
```

The opt-in test loads the prepared position and uses the game's Chat entry point with the SDL software renderer. Casey talks about a dead sister's mug, asks to look through Robin's goods, then makes a confession about the sister after closing barter. The check requires a fresh reply to each remark, a visible answer before the inventory opens, one trade screen and a return to the same conversation. It cancels the transaction and leaves without saving. Ollama also checks canceling an insult and switching away during a streamed trade request. The script prints milestones only. A fallback to native choices fails this check.

To judge the acting, try the same exchange in the game. Listen for Robin noticing a specific detail and changing tone when the story changes. A warm response can fit the character. Offering a list of services would miss the moment. The automated checks leave that judgment to the player.

To capture a fresh pre-trade screenshot, give the Luna replay a new writable PNG path. The replay calls the game's `save_screenshot` on the native dialogue viewport after the barter reply and before the inventory. It excludes the desktop and requires the API backend with `gpt-6-luna`.

```sh
CROSSROADS_PNG="$PWD/.userdata/npc-chat/npc-chat-live.png" tools/llm_runner/check_crossroads.sh api
```

The API and ChatGPT plan have separate credentials. For the latter, use **Sign in with ChatGPT** in the profile's LLM options and select a model that the account offers. For OpenVINO, use **Test runner** with the installed export and CPU before replaying.
