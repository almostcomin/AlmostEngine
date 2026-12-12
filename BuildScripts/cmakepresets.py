#!/usr/bin/env python3
"""
Helpers to query CMakePresets.json.

Keeps engine-side scripts (BuildEngine.py, GenerateVSProjects.py) in sync with
the presets instead of hardcoding target/preset names. CMakePresets.json is
the single source of truth for engine build recipes.
"""

import json
import os
import platform


def presets_file():
    """Absolute path to the engine's CMakePresets.json."""
    engine_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    return os.path.join(engine_root, "CMakePresets.json")


def load_presets():
    with open(presets_file(), "r", encoding="utf-8") as f:
        return json.load(f)


def _condition_met(condition):
    """Evaluate the small subset of preset conditions we use in our file.

    Unknown conditions are treated as met; real CMake enforces them anyway.
    """
    if not condition:
        return True
    if condition.get("type") == "equals":
        lhs = condition.get("lhs", "").replace(
            "${hostSystemName}", platform.system())
        return lhs == condition.get("rhs", "")
    return True


def _chain_conditions_met(preset, presets_by_name, _seen=None):
    """True if the preset's own condition and all ancestors' hold.

    CMake hides (and refuses to use) a preset when any ancestor's condition
    fails, even if the preset itself declares no condition of its own.
    """
    _seen = _seen or set()
    if preset["name"] in _seen:
        return True
    _seen.add(preset["name"])
    if not _condition_met(preset.get("condition")):
        return False
    parents = preset.get("inherits", [])
    if isinstance(parents, str):
        parents = [parents]
    for parent_name in parents:
        parent = presets_by_name.get(parent_name)
        if parent and not _chain_conditions_met(parent, presets_by_name, _seen):
            return False
    return True


def configure_presets():
    """Visible (non-hidden, OS-compatible) configure preset names."""
    presets_by_name = {
        p["name"]: p for p in load_presets().get("configurePresets", [])
    }
    names = []
    for preset in presets_by_name.values():
        if preset.get("hidden"):
            continue
        if not _chain_conditions_met(preset, presets_by_name):
            continue
        names.append(preset["name"])
    return names


def build_presets():
    """All build preset names."""
    return [p["name"] for p in load_presets().get("buildPresets", [])]


def get_build_preset(name):
    """Return the build preset dict with the given name, or None."""
    for preset in load_presets().get("buildPresets", []):
        if preset["name"] == name:
            return preset
    return None


def build_presets_for_target(target):
    """Build presets belonging to a target (named '<target>-<config>')."""
    prefix = target + "-"
    return [n for n in build_presets() if n.startswith(prefix)]


def resolve_binary_dir(preset_name):
    """binaryDir of a configure preset with ${sourceDir} resolved, or None."""
    engine_root = os.path.dirname(presets_file())
    for preset in load_presets().get("configurePresets", []):
        if preset.get("name") == preset_name:
            return preset.get("binaryDir", "").replace("${sourceDir}", engine_root)
    return None


def resolved_cache_variables(preset, presets_by_name=None, _seen=None):
    """Merge cacheVariables along the `inherits` chain (parents first)."""
    if presets_by_name is None:
        presets_by_name = {
            p["name"]: p for p in load_presets().get("configurePresets", [])
        }
    _seen = _seen or set()
    merged = {}
    parents = preset.get("inherits", [])
    if isinstance(parents, str):
        parents = [parents]
    for parent_name in parents:
        if parent_name in _seen:
            continue
        _seen.add(parent_name)
        parent = presets_by_name.get(parent_name)
        if parent:
            merged.update(
                resolved_cache_variables(parent, presets_by_name, _seen))
    merged.update(preset.get("cacheVariables", {}))
    return merged
