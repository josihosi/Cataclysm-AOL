LLM prompt templates for Cataclysm-AOL
====================================

Editing a conversation
----------------------
Start with the same situation as the column in Options → LLM → Prompt contents.
Files are plain UTF-8. Edit the bundled file here for a project change. For a
personal change, copy just that file to the same relative path under the
profile's config/llm_prompts/ directory and edit the copy.

For example, edit follower/condition.txt and keep {{state}} in the line.
Say a sentence to an ally, then open Preview last prompt under Follower.
The next follower prompt uses the new words. Other conversations keep their
own wording. Switching Physical condition off omits the entire section.

- follower/acting.txt guides an ally answering a command or checking in.
  npc_action_prompt.txt arranges the snapshot, reply and native action list.
- ambient/acting.txt guides an overhearing bystander. npc_ambient_prompt.txt
  wraps the snapshot and the latest line for a speech-only reply.
- radio/acting.txt guides scanner contacts. radio/shared.txt adds directions
  on a shared channel. radio/meeting.txt covers discussing a meeting.
  radio/check_in.txt is the separate two-way companion conversation.
- in_person/acting.txt guides face-to-face chat. in_person/quests.txt applies
  to ordinary encounters and in_person/tense.txt to confrontations.
  opening.txt and actor_card.txt wrap content only when the game supplies it.

Files such as identity.txt, condition.txt, opinion.txt and equipment.txt live
beside acting.txt in the relevant folder. For scanner contacts these fields
are in radio/conversation.txt. Keep each {{placeholder}} exactly as written.
Only the values supplied for that section are available. The game substitutes
them once, so braces in player dialogue stay literal.

The game reads conversation templates on each turn. A valid profile file
wins over the bundled file, including copies seeded by older versions.
New dialogue files are not copied automatically. An older full template
without {{acting}} keeps its own directions. To use the separate acting
file, replace those directions with {{acting}}. Reset prompt defaults
restores the switches and leaves all files untouched.

An empty file or missing required slot falls back to the bundle. Section
files also reject unknown or unclosed slots. The game has short defaults
if a section is unavailable. A scanner call needs a valid conversation
template and private role. It stops if either is missing from both places.

The game determines permitted actions, trials, handoffs, reports and
visibility. Keep reply syntax and the native action slots intact. Editing
text cannot grant an action. Wording can reach the selected provider.
Keep credentials, personal stories and private actor cards out of these files.

Other templates
---------------
These tools use their own templates and seed editable copies as needed.
- tools/llm_runner/background_summarizer.py
- tools/llm_runner/prompt_playground.py

Deterministic camp crafting uses these handoff templates.
- basecamp_craft_handoff_snapshot.txt
- basecamp_board_handoff_snapshot.txt
- basecamp_board_handoff_job_line.txt

Important placeholders
----------------------
Keep the following placeholders when present.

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

Radio conversations
-------------------
The radio/conversation.txt file is shared by travelers, bandits and cannibals.
Their private role comes from radio/traveler.txt, radio/bandit.txt or
radio/cannibal.txt.

Keep the following slots in conversation.txt.
- Call context: {{channel}}, {{known_caller}}, {{has_utterance}}
- Character: {{npc_name}}, {{profession_line}}, {{tone_line}},
  {{example_expression_line}}, {{state}}, {{emotions}}, {{personality}}, {{opinion}}
- Equipment: {{wielded}}, {{weapons}}, {{bandage_possible}}, {{inventory}}
- World: {{season}}, {{weather}}, {{agreed_mission_and_outcome}}, {{radio_overmap}}
- Instructions: {{private_radio_role}}, {{acting}}, {{meeting_instructions}}

A radio reply can append the bare | propose_meeting trigger after the speech.
The focused request gets the recent exchange and the same map as the speaker.
It returns a landmark letter or a compass offset from the speaker, such as
4W 2N, followed by an optional list of goods. Offsets count individual overmap tiles.
Use one semicolon field per item with positive quantities and omit units.
The caller reviews and can accept the offer in the radio UI.
