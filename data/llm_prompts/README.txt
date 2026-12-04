LLM prompt templates for Cataclysm-AOL
====================================

These files are the bundled default prompts.

User-editable copies are automatically created in:
  config/llm_prompts/

If you want to change the assistant/NPC tone without touching C++ code,
edit the files in config/llm_prompts after the game has used the LLM once.
Missing files are re-seeded from these bundled defaults.

This folder also contains helper-script prompt templates used by:
- tools/llm_runner/background_summarizer.py
- tools/llm_runner/prompt_playground.py

Those helpers also seed editable copies into config/llm_prompts when needed.

This folder also contains Basecamp handoff templates used by deterministic camp
crafting flows, such as:
- basecamp_craft_handoff_snapshot.txt
- basecamp_board_handoff_snapshot.txt
- basecamp_board_handoff_job_line.txt

Important placeholders
----------------------
Keep these placeholders exactly as written if they appear in a file:

- {{snapshot}}
- {{action_list}}
- {{action_list_with_target}}
- {{npc_name}}
- {{player_utterance}}
- {{items_xml}}
- {{inventory_xml}}
- {{story_text_block}}
- {{request_id}}
- {{job_id}}
- {{query}}
- {{count}}
- {{source_utterance}}
- {{request_subject}}
- {{resolved_recipe}}
- {{status}}
- {{approval_state}}
- {{worker}}
- {{blockers}}
- {{details_token}}
- {{next_token}}
- {{active_count}}
- {{archived_count}}
- {{jobs}}

If a prompt file is missing a required placeholder, the game falls back to the
bundled default version instead of using the broken file.

Radio conversations
-------------------
The radio/conversation.txt file is shared by travelers, bandits and cannibals.
Their private role comes from radio/traveler.txt, radio/bandit.txt or
radio/cannibal.txt. The game seeds missing files under config/llm_prompts/radio
and reads edits on the next transmission.

Keep the following slots in conversation.txt:
- Call context: {{channel}}, {{known_caller}}, {{has_utterance}}
- Character: {{npc_name}}, {{profession_line}}, {{tone_line}},
  {{example_expression_line}}, {{state}}, {{emotions}}, {{personality}}, {{opinion}}
- Equipment: {{wielded}}, {{weapons}}, {{bandage_possible}}, {{inventory}}
- World: {{season}}, {{weather}}, {{agreed_mission_and_outcome}}, {{radio_overmap}}
- Instructions: {{private_radio_role}}, {{meeting_instructions}}

A radio reply can append the bare | propose_meeting trigger after the speech.
The focused request gets the recent exchange and the same map as the speaker.
It returns a landmark letter or a compass offset from the speaker, such as
4W 2N, followed by an optional list of goods. Offsets count individual overmap tiles.
Use one semicolon field per item with positive quantities and omit units.
The caller reviews and can accept the offer in the radio UI.

Tips
----
- You can change tone, wording, examples, and style freely.
- Do not change the output format requirements unless you also change the parser.
- The action prompt is the strictest one; be careful with its formatting rules.
