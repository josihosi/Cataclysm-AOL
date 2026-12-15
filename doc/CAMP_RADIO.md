# Camp radios and the watch

## Playing

1. Examine the bulletin board at a camp you own. Open **Administration** and choose
   **Install a camp radio**. Select a charged, unplugged two-way radio and confirm
   the donation. If you have several sets, check the location, charge and
   listening channel in the picker. **Camp radio** shows the camp's new
   channel. The set and its battery stay there permanently, with free power.
   Keep a second set for yourself.
2. Activate your other two-way radio, choose **Scan channels** and tune to that
   number. If several people share the channel, pick the named camp. A resident
   on site must be able to answer. Close the dial to keep listening or press
   **o** on the dial to stop listening. Each handset remembers its own channel.
3. Try “send help here” and answer the operator's question with a number.
   Alternatively press **F2** to pick a known destination on the overmap.
   **F3** reviews the names, camp and destination. Only **Yes** on that prompt
   sends anyone. Decline, cancel the map, say “cancel”, or close the call to
   discard the draft. Ask for “squad status” or check **Overview → Watch reports**
   and **People** on the board.
4. If you hear a warning, the time in the message is the deadline. Reach the
   camp or the approaching group before then to encounter the real party in
   person. The board keeps the eight most recent reports even if you missed the
   transmission or never installed a radio.

The dial uses the existing 40-channel, 40-overmap-tile range. A warning needs a
powered, tuned handset on your person, an audible speaker at camp, and a player
who can hear. A single call can interrupt waiting or automatic travel. Ordinary
radio transmissions can still attract the attention of a nearby Mi-go receiver.

Orders accept simple English requests, “here” or “to me”, digits and number
words through ten. Use the map for other places. The regular dialogue runner
can supply conversation with a local backend. The game checks every order, name and route
at confirmation. One squad per camp can go out at a time. The operator keeps a
guard home, leaves active jobs and missions alone, and checks routes both ways
on the same level. The squad stands watch for two hours after assembling. If
they haven't gathered in six hours, they turn back. They travel physically,
so a newly blocked route can delay their return.

## What happens while you are away

Only an existing tracked operation at a player-owned camp can start the
15-minute response window. The party uses its ordinary travel and activation
rules until it arrives. Once the watch spots it, the deadline keeps running
even if you travel beyond the party's activation range.

The human approach is checked in
`advance_live_bandit_hostile_approaches`, before the unloaded shakedown wait or
local cannibal handoff. Mi-go expeditions are checked in
`migo_tower::service_operations` before advancing their sweep. The operation
saves its deadline. On expiry the game checks the attackers, current ownership
and actual residents again, then orders the party home. Entering local play
hands the encounter to the normal simulation and consumes the remote opportunity.

- Each able resident counts once. An on-duty guard or patrol counts twice.
  A tie holds the camp. A human fight costs the losing side up to 15 torso HP
  on one character and cannot kill them outright.
- Outnumbering bandits can take one whole, eligible package from an accessible
  camp storage floor tile if it fits a raider's inventory. With nothing to
  carry they fight any residents present. Cannibals fight directly.
- Outnumbering Mi-gos can take one free resident. The normal prisoner template
  creates a new stranger. This encounter moves the existing character and
  gear to an unoccupied resin floor at the expedition's actual home. If there
  is no eligible person or suitable square, they leave without a captive.
  Read the report for the coordinates. Find the prisoner and choose **Come
  with me** in the existing dialogue. You can then post them to camp again.
  There is no separate rescue quest.

## Replaying the native tests

Use a configured tiles build from [the build guide](SETUP.md). Run from the
repository root. For manual play with this build, launch
`build/local-ci/src/cataclysm-tiles --basepath '' --userdir "$profile"`
with `profile` pointing to an empty test directory. Keep the default data
path. Overriding it with `--datadir` also redirects the graphics lookup.

Each call below gets a fresh temporary profile. The UI tests
use the software renderer and submit actions through the game's semantic
controls. Only the small talk transport is scripted by
[the local runner fixture](../tests/npc_chat_providers.py). The human scenarios
set up a tracked party with a real reservation. The Mi-go scenarios start
with a transmission to a four-story tower and let its own residents travel
to the camp. No random campaign encounter or provider account is required.

```sh
cmake --build build/local-ci --target cataclysm-tiles cata_test-tiles
python3 - <<'PY'
import os
import subprocess
import tempfile

filters = [
    "[camp_radio],[waiting_066]",
    "[camp_radio_ui]",
    "[camp_radio_warning_ui]",
    "[camp_radio_travel]",
    "[camp_radio_approach]",
    "[camp_radio_robbery]",
    "[camp_radio_migo]",
    "[camp_radio_migo_local]",
    "[camp_radio_migo_empty]",
    "[camp_radio_migo_missing]",
]
for selection in filters:
    with tempfile.TemporaryDirectory(prefix="camp-radio-") as profile:
        env = dict(os.environ, HOME=profile, PYTHONDONTWRITEBYTECODE="1",
                   SDL_VIDEO_DRIVER="dummy", SDL_VIDEODRIVER="dummy",
                   SDL_AUDIO_DRIVER="dummy", SDL_AUDIODRIVER="dummy")
        subprocess.run(["build/local-ci/tests/cata_test-tiles", "--user-dir=" + profile,
                        "--rng-seed", "12345", selection], env=env, check=True)
PY
```

Add `-s` to the test arguments for the full assertion trace. These excerpts
use seed `12345`. The warning fixture starts just before this transmission.

```text
12:05:00PM: Radio, channel 09 — Tomeka Leung says, "Bandits at Orchard (22,2,0)!  We need help before Year 1, Mar 21 12:20:00PM!"
```

In the separate board fixture the caller declines the first proposal and
selects a different destination on the map.

```text
How many people should I send to (4,2,0)?  I can spare up to 1.
We won't leave camp unguarded.  I can spare 1 at most.  How many?
Send Harper Hill from Orchard to (4,2,0)?  They'll stand watch for two hours there, then come home.  Confirm dispatch or say "cancel".
No dispatch.
How many people should I send to (5,2,0)?  I can spare up to 1.
Harper Hill heading for (5,2,0).  Turn back by Year 1, Mar 21 6:00:00 AM if delayed.
```

The [board tests](../tests/camp_board_test.cpp) drive installation, tuning,
conversation, map choice, both answers to the prompt, movement and return.
The [human encounter tests](../tests/bandit_live_world_test.cpp) cover the
final approach, interruption, fighting, local handoff and a saved robbery.
The [Mi-go tests](../tests/migo_tower_test.cpp) cover local handoff, an empty
camp, missing attackers and the full save, abduction, reload and dialogue rescue.
