# Setup and building

For a first run, choose a backend in [LLM Setup](#llm-setup). You need a working backend for model-driven conversations, not to start the game. If you only want to build from source, skip to [Building from source](#building-from-source).

## What the model actually sees

Say “Mara, stay here” near a follower. C-AOL builds a snapshot from that NPC’s perspective and sends it with your words and the list of actions they can request.

The prompt includes the follower’s condition and disposition, recent conversation, equipment, and a local ASCII map centered on the NPC. If the game finds a matching background summary, it also includes tone and a sample line of dialogue. The coordinate labels let the model refer to a destination. Creature letters let it refer to a target.

- Follow close or at a distance.
- Wait here or hold a position.
- Move to a nearby tile, then wait or hold.
- Equip a gun, melee weapon, or bow.
- Attack a creature marked on the map.
- Flee or stop fleeing.
- Look around and pick up a nearby item.
- Check inventory to wear, wield, activate, drop, or give an item.

<details>
<summary>See a complete follower-command prompt</summary>

This earlier capture shows a follower wait command with a bundled evacuee background summary, the full map and system instructions. For the current layout and your own template edits, use **Preview last prompt** in the game.

```text
Situation:
id: req_0
player name: Alex Xiong
player utterance present: true
player utterance: Miloch, stay here.

Recent conversation newest first:
(none)

your_name: Miloch
your_profession: no_past
your_tone: Survivalist, Resourceful, Desperate, Brave, Complacent
your_example_expression: "I started venturing towards the outskirts of town, picking off zombies here and there."
your_follow_mode: follow-close
your_state[0-10]: morale=4 hunger=0 thirst=0 pain=0 stamina=10 sleepiness=0 hp_percent=10 effects=[npc_flee_player:1]
your_emotions[0-10]: danger_assessment=0 panic=0 confidence=10
your_personality[0-10]: aggression=9 bravery=4 collector=10 altruism=4
your_opinion_of_player[0-10]: trust=7 intimidation=4 respect=6 anger=5

threats: (none)
friendlies: (none)

wielded: wielded="AR "pistol"+1"
weapons: [AR "pistol"+1 (30/30)]
bandage_possible: true

legend:
- ... open area
0 ... obstructive area (movement speed > 100)
6 ... obstructed area
[a - z] ... creature
[A - Z] ... obstructed creature
? ... unlettered creature (not a target handle)
| ... You (NPC)
creature legend with attitude and threat level:
a ... player neutral threat=0/10
map axes: +x east/right, -x west/left, +y north/up, -y south/down
map:
        -20      -10        0        +10      +20
        |.........|.........|.........|.........|
dy=+20                                          
dy=+19                                          
dy=+18                                          
dy=+17                                          
dy=+16                                          
dy=+15                                          
dy=+14                                          
dy=+13                                          
dy=+12                                          
dy=+11                                          
dy=+10                                          
dy=+09                                          
dy=+08                                          
dy=+07                                          
dy=+06                 6666666666               
dy=+05                 6------- 6               
dy=+04              6666--------6               
dy=+03              6 ----------66              
dy=+02              6 00000-----0  6            
dy=+01              6 ----------0  6            
dy=+00              6 00000|----0  6            
dy=-01              6 ------a---0  6            
dy=-02              6 00000------  6            
dy=-03              6 ------6666-  6            
dy=-04              6  6666-       6            
dy=-05              6      -       6            
dy=-06                                          
dy=-07                                          
dy=-08                                          
dy=-09                                          
dy=-10                     6                    
dy=-11                                          
dy=-12                                          
dy=-13                                          
dy=-14                                          
dy=-15                                          
dy=-16                                          
dy=-17                                          
dy=-18                                          
dy=-19                                          
dy=-20                                          
<System>You are controlling a human survivor NPC in a cataclysmic world, exhausted, armed, and trying not to die.Return a single line only, with correct syntax, to be parsed by the game.This line has two to four fields separated by ‘|’ :
<Field 1>The first field is an answer to player_utterance.If player_utterance_present is false, this is a spontaneous check-in with no direct player input.You have decided to team up with the player for now, and must answer as the NPC.Stick to your role, with your emotions and opinions.</Field 1>
<Fields 2-4>Write 1-3 of the following allowed actions exactly:
wait_here, hold_position, follow_close, follow_far, equip_gun, equip_melee, equip_bow, panic_on, panic_off, look_around, look_inventory, idle, attack=<target>, move=<dx>,<dy> <state>
<Explanation allowed actions>
Snapshot field your_follow_mode can be follow-close, follow-afar, or guard/hold.
If the player directly asks you to wait, stay, hold, guard, or stop, use 'wait_here' or 'hold_position' instead of follow actions.
Only use 'idle' when no action change is needed. Do not use 'idle' as a substitute for wait/hold commands.
'wait_here' to stay put, wait here, stand by, and remain with no special tactical position. Use this for ordinary requests to wait or stay.
'hold_position' to hold this exact spot tactically: a doorway, corner, choke point, post, or guarded position. Use this only for explicit hold-this-position / keep-watch / stakeout style orders, not ordinary waiting.
'follow_close' to walk behind, follow close, come here.
'follow_far' to follow from farther away, hang back, give me space.
'equip_gun' to equip gun, rifle, thrower, get ready to shoot.
'equip_melee' to equip melee, get ready to bash, cut, kick, stab.
'equip_bow' to use bow, crossbow, stealth.
'panic_on' to start running, get out of here.
'panic_off' if convincing, to stop fleeing and get your act together.
'look_around' to view your surroundings and pick-up, grab, search, explore for items around you.
'look_inventory': Inspect your inventory to wear, wield, activate, drop on the ground, or give an item.
'move=<dx>,<dy> <state>' to move to a relative destination offset on your snapshot map. Positive x is east/right, negative x is west/left, positive y is north/up, and negative y is south/down. The snapshot map includes dx column markers and dy row labels using that same signed-delta convention. Always include either 'wait_here' or 'hold_position' after the delta.
'attack=<target>' to attack a target with the letter from your map. Any creature with a map letter is a valid explicit target handle, including the player, friendlies, neutrals, and hostiles.
'idle' if none of the above.
</Explanation allowed actions>
</Fields 2-4>
Print only Fields 1-4, separated by | .If you break this format, you have failed.Output a single line with an answer and actions from the allowed list, in fields separated by ‘|’ and no additional text.
<Example Output 1>Blow me.|idle</Example Output 1>
<Example Output 2>Lets put those fucks in the ground.|equip_melee|attack=a</Example Output 2>
<Example Output 3>Providing cover!|wait_here|equip_gun</Example Output 3>
<Example Output 4>Lets get some dinner!|equip_gun|attack=b</Example Output 4>
<Example Output 5>Don't worry, I'm ready to kick some teeth in.|equip_melee</Example Output 5>
<Example Output 6>Locked and loaded.|equip_gun</Example Output 6>
<Example Output 7>Nope, not doing that!|panic_on</Example Output 7>
<Example Output 8>Moving down and holding there.|move=0,-5 hold_position|equip_gun</Example Output 8>
/no_think
Answer directly. No reasoning.
</System>
```

</details>

For a recruited follower, the game asks for one line with spoken dialogue and one to three action tokens separated by pipes. One built-in example is `Providing cover!|wait_here|equip_gun`.

The game parses the reply and checks the requested actions before applying them. Some requests take two calls. For example, when the model asks to look in its inventory, the follow-up lists actual items and possible recipients so it can choose what to give and to whom. The game checks whether the order and item are still valid when the answer comes back.

With an API backend, the provider receives the prompt, including dialogue and gameplay context. A local Ollama model on `127.0.0.1` can handle that on your own machine.

## LLM Setup

Use the guide for your backend:

- [Ollama](llm/ollama.md): local model, no API key.
- [API via any-llm](llm/any-llm.md): hosted model using your provider’s API key.
- [OpenVINO](llm/openvino.md): local model exported for OpenVINO.
- [Sign in with ChatGPT](llm/chatgpt.md): use an eligible ChatGPT plan without an API key.

### Try it in game

Stand near a recruited follower who can hear you. Open the chat menu and choose **Say a sentence**. Try addressing the follower by name and asking them to wait or follow you.

**Options → LLM → Test runner** checks that the backend responds. An in-game exchange checks that the conversation reaches the NPC. If the main menu shows **LLM runner unavailable**, open **LLM settings** or select **Retry**.

To troubleshoot, turn on **Write LLM logs** briefly and see [LLM debugging](../tools/llm_runner/DEBUGGING.md). Review logs for private text before sharing them.

### Choose what goes into a prompt

Expand **Options → LLM → Prompt contents**. Up and down select a section. Left and right select **Follower**, **Ambient**, **Radio** or **In person**. Press Enter or click a cell to switch optional context on or off. Save when leaving Options. **Reset prompt defaults** turns every optional section back on without changing models or edited templates.

**On** includes a section when it is available for that turn. **Fixed** keeps required content such as the follower’s movement grid and target letters, or the radio map used for meeting offers. A dash means the conversation does not use that section. Turning off conversation history keeps the current message and leaves saved memories intact. Item selection, meeting proposals and memory summaries are separate requests.

During play, select a column on **Preview last prompt** and press Enter to inspect its most recent rendered conversation, including private dialogue where applicable. Viewing it sends nothing. The preview stays in memory for the current game. Changing a setting affects future prompts.

To edit the wording, start with the [conversation templates](../data/llm_prompts/README.txt). Each situation has an `acting.txt` file. For a personal edit, copy just the section you want into the same subdirectory of `config/llm_prompts/`. The next applicable turn picks up the change.

## Building from source

Only do this if you want the source tree, want to build the game yourself, or want to work on the fork.

### Clone the repo

```powershell
git clone https://github.com/josihosi/Cataclysm-AOL.git
cd Cataclysm-AOL
```

For the current development alpha, select `dev`:

```powershell
git checkout dev
```

Older `port/*` branches and their releases target different upstream versions; their contents and behavior can differ from the current alpha.

### Build shortcuts in this repo

The repo includes some convenience scripts:

- **Windows build+run** → `build_and_run.cmd`
- **Windows build only** → `just_build.cmd`
- **Linux build+run** → `build_and_run_linux.cmd`
- **Linux build only** → `just_build_linux.cmd`
- **macOS build+run** → `build_and_run_macos.sh`
- **macOS build only** → `just_build_macos.sh`

Examples:

```powershell
.\build_and_run.cmd --unclean
.\just_build.cmd --unclean
```

```bash
./build_and_run_macos.sh --unclean
./just_build_macos.sh --unclean
```

For fuller platform docs, still read the upstream compile docs too:

- [COMPILING.md](c++/COMPILING.md)
- [COMPILING-MSYS.md](c++/COMPILING-MSYS.md)
- [COMPILING-VS-VCPKG.md](c++/COMPILING-VS-VCPKG.md)
- [COMPILER_SUPPORT.md](c++/COMPILER_SUPPORT.md)

## NPC backstory summaries (optional, for modders)

**Players can skip this.** C-AOL bundles short summaries for existing NPC backgrounds. The game loads them when it builds a prompt. An NPC without a matching summary can still talk and take commands. Their prompt simply omits the tone and sample dialogue fields.

If you add or change NPC backstories, you can write the short summaries by hand or generate them ahead of time from existing dialogue. The game reads topic summaries from `npcs/Backgrounds/Summaries_short/` and named NPC overrides from `npcs/Backgrounds/Summaries_extra/`, relative to the game data or an active mod. The bundled [topic examples](../data/json/npcs/Backgrounds/Summaries_short) and [named NPC examples](../data/json/npcs/Backgrounds/Summaries_extra) show the formats.

### Generate a summary for a mod NPC

The [core summary registry](../data/json/npcs/Backgrounds/summary_registry.json) lists named NPCs selected for summaries. For a new character, create a separate `summary_registry.json` at your mod root and add an entry like this:

```json
{
  "version": 1,
  "path_root": ".",
  "generated_output": "npcs/Backgrounds/Summaries_extra/generated_named_npcs.json",
  "entries": [
    {
      "id": "mara",
      "tier": "auto",
      "selectors": ["name:Mara", "topic:TALK_MYMOD_MARA"],
      "source_files": ["npcs/mara_dialogue.json"]
    }
  ]
}
```

Point `source_files` at the JSON files containing the NPC’s `talk_topic` dialogue. The generator reads the NPC lines from those files. Selectors tell the game which NPC should receive the finished summary, by name or by a matching dialogue topic. Use a topic specific to that character if names might overlap. Input and output paths are relative to `path_root`, which is relative to the registry file.

From the C-AOL source checkout, pass your registry to the [background summarizer](../tools/llm_runner/background_summarizer.py). Preview the entry first:

```sh
python tools/llm_runner/background_summarizer.py --registry path/to/my_mod/summary_registry.json --backend ollama --ollama-model mistral --only-entry mara --dry-run
```

Check that the preview reports a resolved source file and NPC lines. Remove `--dry-run` with Ollama running to write the summary, then review it and ship the generated JSON with your mod. C-AOL reads that output when the mod is active.

For backgrounds shared by multiple NPCs, the generator uses the [backgrounds table of contents](../data/json/npcs/Backgrounds/backgrounds_table_of_contents.json) and takes a topic ID via `--only-topic`. Run `--help` for custom source and output paths. Summary generation can use Ollama or OpenVINO independently of the in-game dialogue backend.
