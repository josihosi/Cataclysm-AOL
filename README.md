# Cataclysm: Arsenic and Old Lace

C-AOL is a vibe-coded fork of Cataclysm: Dark Days Ahead (with a legacy Cataclysm-TLG build). The goal is to make the world feel alive: better NPC AI, conversations you can have in your own words, and improvements to everyday survival.

Call another group on the radio and arrange to meet. Be careful where you light a fire. You’re not the only one who can see the smoke.

**[Download a build](https://github.com/josihosi/Cataclysm-AOL/releases)** · **[Watch the gameplay video](https://www.youtube.com/watch?v=3-3gJbJabyI)** · [Setup and build guide](doc/SETUP.md) · **[Join CDDA Vibecoders on Discord](https://discord.gg/Un3tx5EF2)**

## Set up AI dialogue

**A working LLM backend is required for the full C-AOL experience.** Open **Options → LLM**, choose a backend, then run **Test runner**. If the main menu says **LLM runner unavailable**, use **LLM settings** to fix the setup and **Retry** to check it again. The game can still start without a working backend, but model-driven dialogue needs one.

- **[Ollama setup](doc/llm/ollama.md)**: Start here if you want to run the model locally without an API key.
- **[API via any-llm setup](doc/llm/any-llm.md)**: Use a supported provider and a model your API key can access.
- **[OpenVINO setup](doc/llm/openvino.md)**: Use a compatible local model exported for OpenVINO.
- **[Sign in with ChatGPT](doc/llm/chatgpt.md)**: Use an eligible ChatGPT plan for NPC dialogue without an API key.

## What’s different from CDDA?

- Smoke and light can be seen on the overmap.
- Hostile camps can notice and send scouts.
- Some threats hunt differently.
- Talk to NPCs in your own words.
- Basecamp improvements.
- Radio calls and in-person meetups in the upcoming radio build.

## Get started

Pick an archive for your platform from [GitHub Releases](https://github.com/josihosi/Cataclysm-AOL/releases). For source builds, see the [build guide](doc/SETUP.md#building-from-source). Start a fresh world for your first run and press **?** in game to see commands and key bindings.

C-AOL is an **alpha in active development**. Expect performance issues and bugs. And tell me about them, please.

## Credits and license

Thank you to Whales, the original Cataclysm author, and to Kevin Granade and the developers and contributors of [Cataclysm: Dark Days Ahead](https://github.com/CleverRaven/Cataclysm-DDA). Thanks also to the [Cataclysm-TLG](https://github.com/Cataclysm-TLG/Cataclysm-TLG) contributors. The current release doesnt cover TLG, but theres a legacy LLM release on TLG. C-AOL builds on their work and modifies the game systems described above. See the [in-game credits](data/credits/en.credits) and [GitHub contributors](https://github.com/josihosi/Cataclysm-AOL/graphs/contributors) for more names and contributions.

Cataclysm is licensed under [Creative Commons Attribution-ShareAlike 3.0 Unported](https://creativecommons.org/licenses/by-sa/3.0/). See [LICENSE.txt](LICENSE.txt) for the project’s license and bundled component notices.

The release tilesets come from CDDA-Tilesets and Cuteclysm by pixel-32. Sound effects come from CC-Sounds, a continuation of SkyBreach’s soundpack. The packages include asset-specific licenses and credits alongside the assets. [CDDA-Tilesets](https://github.com/I-am-Erk/CDDA-Tilesets) · [Cuteclysm](https://github.com/pixel-32/CDDA-tileset) · [CC-Sounds](https://github.com/Fris0uman/CDDA-Soundpacks)

Music in the earlier v2.0.0 packages was composed and produced by CO.AG. [CO.AG Music](https://www.youtube.com/channel/UCcavSftXHgxLBWwLDm_bNvA)

Bug reports and playtest stories are welcome. If you include an LLM debug log, review it for private content first.

<details>
<summary>ASCII title art</summary>

```text
 @@@@@          @                  @@                       @                                      .--::.-=-=-*+=.
 @   @   @@    @@@    @@@    @@     @@           @@@   @@@                                      .....  .:*#*-:   .
 @         @@   @        @ @@   @   @@   @   @  @     @@@@@@                                  .:..-::..:.::
 @     @@  @@   @    @@  @ @@       @@   @   @   @@@@ @@@@@@                                ==-:-:==:. ..:-+==-*%::--..    .
 @@@@@  @@@@@   @@@  @@@@@  @@@@@   @@   @@@@@  @@@@@ @ @@@@                              -......::--:....::... .-+.   .    ..
                         @@   @@@@@      @@@@@                                           =#=.  .:-=+=::.     .:.
       @@     @@ @@    @@  @@ @@      @@   @@  @@    @@ @@                              :+*#-:..   :-:..     .::.
       @@      @   @@  @      @@      @@@  @@  @@   @@                                   .-=+-=:.     :.      .. ..
       @@      @   @@  @@     @@      @@@  @@  @@  @@                                  ...:::-*%#=:.     .          . .
      @ @@     @   @@  @@@    @@@@@   @@@@ @@  @@  @@                                  .:::--*@@@@%#*-::.
      @ @@     @  @@    @@@   @@      @ @@ @@  @@  @@                                .:.:-:-+%@@@@@@@%%#*+=-:.      ...:--.
     @   @@    @@@        @@  @@      @  @@@@  @@  @@                                : .:---+%@@@@@@@%%%%%%%#=:.::-**+*++==-
     @   @@    @ @@        @@ @@      @  @@@@  @@  @@                                .  :::=*%%@@@@%@@%%%%##%%%###********++=:
    @    @@    @ @@        @@ @@   @  @   @@@  @@  @@                                :  :-:=*%%%@@@@@@%%%#%%%%%%%#######***++-.
    @     @@   @  @@  @@   @  @@  @@  @    @@  @@   @@                               -..::-=*%%%@@@@@%%###%%%%%%%%%%###**++++=:
   @@     @@  @@        @@     @  @   @        @@    @@@@                          #@=:...-*%%@@@@@%%%%%%##%%%%%%%%%%#*****+++=.
                                   @                                              #=-+...=#%%%%#=:-=*#%%%%##########**=-:...-+*+  :--
                        @ @@@@@@@@ @                                              *-*%=.:#%%%*=-::.   .:-=+**##***-:.  .:::--=++.:*+
                        @@ @   @ @@@                                              =+#*+-:#%%#+****+========+***++=--========++++.-*:
        @ @   @@    @@@@      @@       @     @ @@ @@ @                    +#*:    .##-=+=#%%#*++=-***+=:--=+**++=------:---===++:+*.     =%%%=
       @   @  @@    @@ @@     @@       @@   @@    @@                    +@@@@@@-   *%=+%*%%##*+=-:+: .*=---*%#*=---==  :*:.=++++=**    .@@@@@@@.
      @@   @@ @@    @@  @     @@       @@   @     @@                   .@@@@@@@@.   @%*#%%%%%%##%%%#+*%#*#*%@%#*++++##***++++++++*+   .@@@@@@@@=
      @@   @@ @@    @@  @@    @@      @ @  @@     @@@@                  @@@@@@@@@   #%%####%%%%%%%#*+++*#%%@@%#*++*++====++**+++++-   #@@@@@@@@:
      @@   @@ @@    @@  @@    @@      @ @@ @@     @@                  .#@%%@@@@@@@:  :*+=###%%%@@%%####%%@@@@%#**+**********+++=:   :%@@@%%%%%%%+
      @@   @@ @@    @@  @     @@     @@@@@ @@     @@                 #%%%%%%%%@@@@@@+.   =###%%%%%%%%@%%%@@@@%#***+++*****+++++: .*@@@@@%%%%%%%%%%=
      @@   @  @@ @  @@ @      @@  @  @   @@ @@    @@  @             +%###%%%%%%%@%@@@@@#::######%%%%%%%#%%%@@%#*++++++***++===+#@@@@%%%%%%%%%%####*
        @ @   @@@@  @@@       @@@@@ @@   @@  @@@  @@@@@             .%######%%%%%%%%%@@@@@##########****#@@@@%#***+===++======*@%@%%%%%%%%%######%=
                                                                      *#%%#+.    =#%%%%%@@%####**#*++++**+=#%#**=:+*+=========#@%%%%*:     .=###=
                                                                                      *%%%%#####**+++#%%%%%#+::==+++++========*#=
                                                                                          =###**#*##%%%%%%#*+-===++++++======-
                                                                                            -#*###%%#*******+**++==-===+====-
                                                                                             :**###*+--==-::::::::-+--=====.
                                                                                              .***+++***#%####*+++=-=----=.
                                                                                               ++++=++==--::...:--------=
                                                                              .--.        :*%@@@#+****#*%%@%###*+======+@@%+.
                                                                            =@@@@@@@%##%@@@@%%%%%#*+*#%%%%%**#*+++++==#%%@@@@@@%*+*%@@@@@@+
                                                                            @@@@@@@@@@@@@%%%%%%%*.  .+****+==+++===- :#%%%%%%@@@@@@@@@@@@@@+
                                                                            %@@@@@@@@@@@%%%%%=          ..:::-:::.      .+%%%%%%@@@@@@@@@@@=
                                                                             *@@@@@@@@%%%%=                                 =%%%%@@@@@@@@@-
                                                                               *@%@@@%%%+                                     =%%%@@%@@%:
                                                                               *%%%%%%%#                                       =%%%%%%%@.
                                                                               +%####%%                                         #%#%%#%%.
                                                                                =###%#                                           *%###%
```
</details>
