"""Player setup and native receipt checks, no live game or model."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import factory_player as player


NPC = dict(kind="npc", id=17, name="Bystander", pos=[10, 4, 0])
MONSTER = dict(kind="monster", name="zombie dog", pos=[8, 3, 0])


def intervention(target, index=0):
    """Match the creature-debug receipt format used by the native setup hook."""
    identity = f"character:{target['id']}" if target["kind"] == "npc" else "process:0x7100"
    return dict(schema="caol-debug-creature-intervention-v1", operation="native_debug_kill",
                run_id="run-a", request_id=f"factory-setup-{index}", identity=identity,
                observed_turn=500, absolute_ms=target["pos"], name=target["name"],
                gameplay_credit=False, before=dict(dead=False, hp=40), after=dict(dead=True, hp=0))


def receipt(**changes):
    base = dict(ok=True, run_id="run-a", player=[10, 3, 0], turn=500, traits_before=[],
                traits_after=["DEBUG_LS", "DEBUG_NODMG"], safe_mode_before=True, safe_mode_after=False,
                auto_safe_mode_before=True, auto_safe_mode_after=False, interventions=[])
    return {**base, **changes}


class FactoryPlayerTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.result = self.root / "player-setup.json"

    def verify(self, record, **spec):
        self.result.write_text(json.dumps(record), encoding="utf-8")
        return player.verify(self.root, spec, run_id="run-a")

    def test_default_observer_is_invincible_without_extra_vision_or_speed(self):
        self.assertEqual(player.settings({}), dict(preset="observer", mutations=["DEBUG_LS", "DEBUG_NODMG"],
                                                    safe_mode="off", distractions=[]))
        env = player.environment(self.root, {})
        self.assertEqual(env["OPENCLAW_FACTORY_PLAYER_RESULT"], str(self.result))
        self.assertEqual(env["OPENCLAW_FACTORY_PLAYER_TRAITS"], "DEBUG_LS,DEBUG_NODMG")
        self.assertEqual(env["OPENCLAW_FACTORY_SAFE_MODE"], "off")
        self.assertEqual(json.loads(env["OPENCLAW_FACTORY_DISTRACTIONS"]), [])
        self.assertFalse(self.result.exists())
        self.assertEqual(self.verify(receipt())["requested"], ["DEBUG_LS", "DEBUG_NODMG"])

    def test_long_watch_only_for_an_hour_of_stationary_observation(self):
        for mode, turns, expected in (("stationary", 3599, "observer"),
                                      ("stationary", 3600, "long_watch"),
                                      ("stationary", 7200, "long_watch"),
                                      ("scout_walk", 7200, "observer")):
            with self.subTest(mode=mode, turns=turns):
                self.assertEqual(player.settings(dict(mode=mode, turns=turns))["preset"], expected)
        traits = ["DEBUG_LS", "DEBUG_NODMG", "DEBUG_NOTEMP"]
        actual = self.verify(receipt(traits_after=traits), mode="stationary", turns=3600)
        self.assertEqual(actual["requested"], traits)
        self.assertEqual(player.settings(dict(mode="stationary", turns=7000,
                                              preset="observer"))["mutations"], ["DEBUG_LS", "DEBUG_NODMG"])

    def test_addons_are_explicit_and_deduplicated(self):
        for preset, extra in (("travel", ["DEBUG_STAMINA"]), ("night_survey", ["DEBUG_NIGHTVISION"]),
                              ("craft_setup", ["DEBUG_CS", "DEBUG_CNF"])):
            self.assertEqual(player.settings(dict(preset=preset))["mutations"],
                             sorted(["DEBUG_LS", "DEBUG_NODMG"] + extra))
        config = dict(preset="travel", mutations=["DEBUG_CARDIO", "DEBUG_STAMINA", "DEBUG_CARDIO"])
        self.assertEqual(player.environment(self.root, config)["OPENCLAW_FACTORY_PLAYER_TRAITS"],
                         "DEBUG_CARDIO,DEBUG_LS,DEBUG_NODMG,DEBUG_STAMINA")

    def test_as_saved_preserves_existing_traits_and_safety_unless_overridden(self):
        spec = dict(mode="stationary", turns=4000, preset="as_saved")
        self.assertEqual(player.settings(spec), dict(preset="as_saved", mutations=[],
                                                     safe_mode="preserve", distractions=[]))
        saved = ["DEBUG_NIGHTVISION"]
        record = receipt(traits_before=saved, traits_after=saved,
                         safe_mode_after=True, auto_safe_mode_after=True)
        self.assertEqual(self.verify(record, **spec)["requested"], [])
        with self.assertRaises(ValueError):
            self.verify(dict(record, safe_mode_after=False), **spec)
        with self.assertRaises(ValueError):
            self.verify(dict(record, auto_safe_mode_after=False), **spec)
        self.verify(receipt(traits_before=saved, traits_after=saved + ["DEBUG_LS"]),
                    **spec, mutations=["DEBUG_LS"], safe_mode="off")
        self.verify(dict(record, safe_mode_before=False), **spec, safe_mode="on")

    def test_stop_if_waiting_is_the_subject_or_the_character_is_unprotected(self):
        for spec in (dict(mode="explore"), dict(interrupt_response="flee"), dict(challenge="wait"),
                     dict(preset="as_saved")):
            self.assertEqual(player.wait_policy(spec), "stop")
        self.assertEqual(player.wait_policy(dict(mode="stationary")), "ignore")
        for policy in ("ignore", "safe", "stop"):
            self.assertEqual(player.wait_policy(dict(policy=policy)), policy)
        for policy in ("auto", None, True):
            with self.assertRaises(ValueError):
                player.wait_policy(dict(policy=policy))

    def test_unknown_preset_trait_mode_or_invalid_target_never_reaches_environment(self):
        for spec in (dict(preset="unknown"), dict(preset=[]), dict(safe_mode=False),
                     dict(mutations=["DEBUG_UNKNOWN"]), dict(mutations="DEBUG_NODMG"),
                     dict(mutations=[False]), dict(distractions=NPC), dict(protected_npcs=["17"]),
                     dict(distractions=[dict(NPC, pos=[10, 4, False])]),
                     dict(distractions=[dict(NPC, id=0)]), dict(distractions=[dict(NPC, id=True)]),
                     dict(distractions=[dict(MONSTER, id=17)]),
                     dict(distractions=[dict(MONSTER, name="")]),
                     dict(distractions=[NPC, dict(MONSTER, pos=NPC["pos"])]),
                     dict(distractions=[NPC, dict(NPC, pos=[11, 4, 0])])):
            with self.subTest(spec=spec), self.assertRaises(ValueError):
                player.environment(self.root, spec)

    def test_protect_the_scout_pair_and_named_participants(self):
        for actor in (4, 5, 7, 8, 17):
            with self.subTest(actor=actor), self.assertRaises(ValueError):
                player.settings(dict(scouts=True, protected_npcs=[17], distractions=[dict(NPC, id=actor)]))
        with self.assertRaises(ValueError):
            player.settings(dict(protected_npcs=[17], distractions=[NPC]))
        cfg = player.environment(self.root, dict(scouts=True, distractions=[NPC, MONSTER]))
        self.assertEqual(json.loads(cfg["OPENCLAW_FACTORY_DISTRACTIONS"]), [NPC, MONSTER])

    def test_missing_corrupt_or_incomplete_receipt_fails_closed(self):
        with self.assertRaises(ValueError):
            player.verify(self.root, {})
        self.result.write_text("{", encoding="utf-8")
        with self.assertRaises(ValueError):
            player.verify(self.root, {})
        for key in ("run_id", "auto_safe_mode_before", "turn", "player", "ok", "safe_mode_before", "safe_mode_after",
                    "auto_safe_mode_after", "traits_before", "traits_after", "interventions"):
            record = receipt()
            del record[key]
            with self.subTest(missing=key), self.assertRaises(ValueError):
                self.verify(record)
        for record in (None, [], receipt(ok=1), receipt(turn=True), receipt(player=[1, 2, False]),
                       receipt(safe_mode_before=1), receipt(safe_mode_after=0),
                       receipt(auto_safe_mode_after=True), receipt(interventions=None),
                       receipt(traits_before=[{}]), receipt(run_id="wrong")):
            with self.subTest(record=record), self.assertRaises(ValueError):
                self.verify(record)

    def test_extra_power_lost_existing_trait_or_unrequested_intervention_rejected(self):
        for change in (dict(traits_after=[]), dict(traits_after=["DEBUG_LS", "DEBUG_NODMG", "DEBUG_SPEED"]),
                       dict(traits_before=["DEBUG_LIGHT"]),
                       dict(interventions=[intervention(MONSTER)])):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.verify(receipt(**change))

    def test_only_exact_native_interventions_accepted(self):
        rows = [intervention(NPC), intervention(MONSTER, 1)]
        spec = dict(distractions=[NPC, MONSTER])
        record = self.verify(receipt(interventions=rows), **spec)
        self.assertEqual(record["interventions"], rows)
        for bad in (rows[:1], rows[::-1], [rows[0], None],
                    [rows[0], dict(rows[1], identity="process:")],
                    [rows[0], dict(rows[1], identity="character:17")]):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                self.verify(receipt(interventions=bad), **spec)

    def test_intervention_must_match_action_actor_location_turn_and_actual_transition(self):
        for change in (dict(observed_turn=499), dict(identity="character:18"), dict(absolute_ms=[0, 0, 0]),
                       dict(name="Other"), dict(gameplay_credit=True), dict(gameplay_credit=0),
                       dict(before=dict(dead=True)), dict(after=dict(dead=False)), dict(after=None),
                       dict(operation="unknown"), dict(schema="unknown"), dict(request_id="other"),
                       dict(run_id="another-game")):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.verify(receipt(interventions=[dict(intervention(NPC), **change)]), distractions=[NPC])


class DamageObservationTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.trace = self.root / "damage.jsonl"
        self.spec = dict(mode="stationary", turns=5, damage_after=2)
        self.setup = receipt()
        self.frames = [
            dict(ok=True, run_id="run-a", turn=turn, player=[10, 3, 0],
                 traits=["DEBUG_LS"], hp=dict(arm_l=70, torso=80))
            for turn in range(502, 506)]
        self.frames[0]["traits_before"] = ["DEBUG_NODMG", "DEBUG_LS"]

    def evaluate(self, frames, end=505):
        self.trace.write_text("".join(json.dumps(row) + "\n" for row in frames), encoding="utf-8")
        return player.damage_result(self.root, self.spec, self.setup, end_turn=end)

    def test_release_environment_and_boundaries(self):
        normal = player.environment(self.root, dict(mode="stationary", turns=5))
        self.assertNotIn("OPENCLAW_FACTORY_DAMAGE_TRACE", normal)
        for offset in (0, 4):
            env = player.environment(self.root, dict(self.spec, damage_after=offset))
            self.assertEqual(env["OPENCLAW_FACTORY_DAMAGE_AFTER"], str(offset))
            self.assertEqual(env["OPENCLAW_FACTORY_DAMAGE_TRACE"], str(self.trace.resolve()))
            self.assertEqual(env["OPENCLAW_FACTORY_PLAYER_TRAITS"], "DEBUG_LS,DEBUG_NODMG")
        for change in (dict(mode="explore"), dict(mode="scout_walk"), dict(scouts=True),
                       dict(damage_after=-1), dict(damage_after=5), dict(damage_after=None),
                       dict(damage_after=False), dict(damage_after=0.5), dict(preset="as_saved"),
                       dict(preset="as_saved", mutations=["DEBUG_NODMG"]),
                       dict(preset="as_saved", mutations=["DEBUG_LS"])):
            with self.subTest(change=change), self.assertRaises(ValueError):
                player.environment(self.root, dict(self.spec, **change))

    def test_extra_protection_is_rejected_even_if_inherited(self):
        for trait in ("DEBUG_PREVENT_DEATH", "DEBUG_HP", "DEBUG_HP_REGEN", "MUT_DEBUG_FREE_DODGES"):
            with self.subTest(trait=trait):
                with self.assertRaises(ValueError):
                    player.settings(dict(self.spec, mutations=[trait]))
                existing = receipt(traits_before=[trait], traits_after=[*player.STANDARD, trait])
                (self.root / "player-setup.json").write_text(json.dumps(existing), encoding="utf-8")
                with self.assertRaises(ValueError):
                    player.verify(self.root, self.spec, run_id="run-a")
                self.setup = existing
                with self.assertRaises(ValueError):
                    self.evaluate(self.frames)

    def test_loss_on_one_limb_survives_healing_and_offsetting_gain(self):
        self.frames[2]["hp"] = dict(arm_l=65, torso=86)
        result = self.evaluate(self.frames)
        self.assertEqual((result["release_turn"], result["end_turn"], result["samples"]), (502, 505, 4))
        self.assertEqual(result["first_loss_turn"], 504)
        self.assertEqual(result["loss"], {"arm_l": 5})
        self.assertEqual(result["baseline_hp"], self.frames[0]["hp"])
        self.assertEqual(result["first_loss_hp"], self.frames[2]["hp"])
        self.assertEqual(result["end_hp"], self.frames[3]["hp"])

    def test_release_and_preexisting_injury_are_not_damage(self):
        self.frames[1]["hp"]["arm_l"] += 1
        result = self.evaluate(self.frames)
        self.assertIsNone(result["first_loss_turn"])
        self.assertIsNone(result["first_loss_hp"])
        self.assertEqual(result["loss"], {})
        self.assertIsNone(self.evaluate(self.frames[:1], end=502)["first_loss_turn"])

    def test_zero_offset_and_exact_retained_traits(self):
        self.spec.update(damage_after=0, preset="long_watch")
        self.setup["traits_after"].append("DEBUG_NOTEMP")
        self.frames[0]["traits_before"].append("DEBUG_NOTEMP")
        for row in self.frames:
            row["turn"] -= 2
            row["traits"].append("DEBUG_NOTEMP")
        self.frames[-1]["hp"]["torso"] -= 1
        self.assertEqual(self.evaluate(self.frames, end=503)["first_loss_turn"], 503)
        self.frames[-1]["traits"].remove("DEBUG_NOTEMP")
        with self.assertRaises(ValueError):
            self.evaluate(self.frames, end=503)

    def test_missing_corrupt_or_discontinuous_samples_even_after_loss(self):
        for content in (None, "{", "", "[]\n"):
            if content is not None:
                self.trace.write_text(content, encoding="utf-8")
            with self.subTest(content=content), self.assertRaises(ValueError):
                player.damage_result(self.root, self.spec, self.setup, end_turn=505)
        a, b, c, d = self.frames
        b["hp"]["arm_l"] -= 9
        for rows in ([b, c, d], [a, b, d], [a, b, c], [a, b, c, c, d],
                     [a, b, d, c], [a, b, c, d, dict(d, turn=506)]):
            with self.subTest(turns=[x["turn"] for x in rows]), self.assertRaises(ValueError):
                self.evaluate(rows)
        for end in (None, True, 501, 506):
            with self.subTest(end=end), self.assertRaises(ValueError):
                self.evaluate(self.frames, end=end)

    def test_rejects_wrong_game_position_release_traits_or_health(self):
        a, b, c, d = self.frames
        for change in (dict(ok=False, error="No release"), dict(error="unknown"), dict(run_id="other"),
                       dict(player=[9, 3, 0]), dict(player=[10, 3, False]), dict(turn=503.0),
                       dict(traits=[]), dict(traits=["DEBUG_LS", "DEBUG_NODMG"]),
                       dict(traits=["DEBUG_LS", "DEBUG_HP_REGEN"]), dict(traits_before=["DEBUG_LS"]),
                       dict(hp={}), dict(hp={"arm_l": 50}), dict(hp={"arm_l": 5.2, "torso": 80}),
                       dict(hp={"arm_l": False, "torso": 80})):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.evaluate([a, dict(b, **change), c, d])
        for before in ([], ["DEBUG_LS"], ["DEBUG_LS", "DEBUG_NODMG", "DEBUG_SPEED"]):
            with self.subTest(before=before), self.assertRaises(ValueError):
                self.evaluate([dict(a, traits_before=before), b, c, d])


if __name__ == "__main__":
    unittest.main()
