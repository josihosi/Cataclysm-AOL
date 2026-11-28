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
- Call context: {{channel}}, {{known_caller}}, {{has_utterance}}, {{utterance}},
  {{audible_address_line}}, {{shared_radio_history}}
- Character: {{npc_name}}, {{profession}}, {{tone_line}},
  {{example_expression_line}}, {{state}}, {{emotions}}, {{personality}}, {{opinion}}
- Equipment: {{wielded}}, {{weapons}}, {{bandage_possible}}, {{inventory}}
- World: {{season}}, {{weather}}, {{agreed_mission_and_outcome}}, {{radio_overmap}}
- Instructions: {{private_radio_role}}

The reply starts with audible speech. The optional private proposal format is
|propose_meeting=KEY[;positive numeral ITEM ...]. Use one semicolon field per
item and liters for water. A key alone means the caller brings nothing. The
current radio chat displays the speech before the pipe. Proposal execution and
saved meeting state come in a later step.

Tips
----
- You can change tone, wording, examples, and style freely.
- Do not change the output format requirements unless you also change the parser.
- The action prompt is the strictest one; be careful with its formatting rules.
