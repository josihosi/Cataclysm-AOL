"""Objective-level scout assessment for a discovery run.

Use the sensor's continuity, identity and physical-arrival checks. Keep its
historical classifier and explanatory labels out of the investigation brief.
"""
from __future__ import annotations

from factory_scout import _rows, _sample


def flight(spec, path, facts):
    """Judge one observation window without specifying a predicted failure."""
    start = facts.get("start")
    end = facts.get("last")
    if (not start or not end or facts["outcome"] == "interrupted" or
            facts["interrupts"] or (spec["mode"] == "scout_walk" and not facts["back"])):
        return "interrupted", "Observation incomplete or interrupted", []
    if spec["mode"] == "stationary" and (facts["walked"] or facts["shifts"]):
        return "inconclusive", "Stationary observation disturbed", []
    target = start["watch"]
    if facts["arrived"]:
        return "pass", f"Both scouts reached {target} on turn {facts['arrival_turn']}", []
    turns = facts["turns"]
    if turns != spec["turns"] or end["phase"] != "outbound":
        return "inconclusive", "No complete outbound observation", []

    # Collect physical samples of the first change and the full window.
    # No future revision, source diagnosis or historical acceptance tag.
    first = []
    changed_turn = None
    for row in _rows(path):
        if changed_turn is not None and row["turn"] != changed_turn:
            break
        if not any(p["site"] == start["site"] for p in row["parties"]):
            continue
        sample = _sample(row, start["site"])
        if changed_turn is None:
            if all(sample[k] == start[k] for k in ("positions", "owner", "phase", "waypoint")):
                continue
            changed_turn = row["turn"]
        first.append({k:sample[k] for k in ("turn", "player", "positions", "owner", "phase", "waypoint")})

    summary = f"Assigned lookout {target} not reached in {turns} turns. Map shifts {facts['shifts']}."
    if any(start[k] != end[k] for k in ("positions", "owner", "phase", "waypoint")):
        return "inconclusive", summary + " Some progress observed.", []
    finding = dict(case=spec["id"], signature="scout-arrival-window",
                   expected="Both members physically arrive at their assigned lookout",
                   actions=[*spec.get("walk", []), f"wait on this square until turn {end['turn']}"],
                   before=start, after=end, turn=changed_turn if first else end["turn"],
                   observations=first, evidence=summary, related=True,
                   check={"path":["arrived"], "op":"equals", "value":True})
    return "fail", summary, [finding]


def link_comparisons(findings):
    """Use one investigation for the same party and outcome in paired controls."""
    unique = []
    for finding in findings:
        if finding.get("signature") != "scout-arrival-window":
            unique.append(finding)
            continue
        matched = next((f for f in unique if f["signature"] == finding["signature"]
                        and f["before"] == finding["before"] and f["after"] == finding["after"]), None)
        if not matched:
            unique.append(finding)
        else:
            matched.setdefault("comparisons", []).append(finding)
    return unique
