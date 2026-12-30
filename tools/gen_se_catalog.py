"""
Generates src/se_catalog.h from a JSON list of [se_id, se_name] pairs.
Usage: python tools/gen_se_catalog.py --input se_table.json --output src/se_catalog.h
"""
import argparse
import json
import os


def classify(idx, name):
    if "DUMMY" in name:
        return ("CAT_NONE", "HP_NONE", 0.0)

    if name.startswith("SE_MIX_"):
        if "ROTATE" in name: return ("CAT_ALCHEMY", "HP_MIX_ROTATE", 0.55)
        if "ADD" in name or "COMPONENT_PUT" in name: return ("CAT_ALCHEMY", "HP_MIX_PUT", 0.72)
        if "LINK" in name: return ("CAT_ALCHEMY", "HP_MIX_LINK", 0.85)
        if "EFF_LVUP" in name or "ALCHEMY_LVUP" in name: return ("CAT_ALCHEMY", "HP_MIX_LVUP", 0.88)
        if "POT" in name or "WORKING" in name: return ("CAT_ALCHEMY", "HP_MIX_POT_STIR", 0.70)
        if "COOP_SKILL" in name: return ("CAT_ALCHEMY", "HP_MIX_COOP", 0.92)
        if "BIG_LIGHT_BALL" in name or "SUCCESS_UP" in name or "COMPLETE" in name:
            return ("CAT_ALCHEMY", "HP_MIX_GREAT_SUCCESS", 1.00)
        if "SUCCESS" in name or "COPY_COMPLETE" in name: return ("CAT_ALCHEMY", "HP_MIX_COMPLETE", 0.90)
        if "LIGHT_HIT" in name: return ("CAT_ALCHEMY", "HP_MIX_PUT", 0.80)
        if "LIGHT" in name or "START" in name: return ("CAT_ALCHEMY", "HP_MIX_LINK", 0.68)
        return ("CAT_ALCHEMY", "HP_MIX_PUT", 0.60)

    if name.startswith("SE_FOT_"):
        if "ENEMY_" in name:
            if "_L_" in name or "_L" in name:
                return ("CAT_FOOTSTEP", "HP_FOOT_STONE", 0.42)
            return ("CAT_NONE", "HP_NONE", 0.0)
        if "_RELEASE" in name: return ("CAT_NONE", "HP_NONE", 0.0)
        if "SLIDE_" in name: return ("CAT_FOOTSTEP", "HP_FOOT_SLIDE", 0.46)
        if "ADD_RAIN" in name: return ("CAT_FOOTSTEP", "HP_FOOT_WATER", 0.22)
        if "WATER" in name or "RAIN" in name: return ("CAT_FOOTSTEP", "HP_FOOT_WATER", 0.48)
        if "SNOW" in name or "ICE" in name: return ("CAT_FOOTSTEP", "HP_FOOT_SNOW", 0.45)
        if "GRASS" in name or "CARPET" in name: return ("CAT_FOOTSTEP", "HP_FOOT_GRASS", 0.32)
        if "WOOD" in name: return ("CAT_FOOTSTEP", "HP_FOOT_WOOD", 0.42)
        if "SAND" in name: return ("CAT_FOOTSTEP", "HP_FOOT_SAND", 0.36)
        if "STEEL" in name: return ("CAT_FOOTSTEP", "HP_FOOT_METAL", 0.48)
        return ("CAT_FOOTSTEP", "HP_FOOT_STONE", 0.40)

    if name.startswith("SE_HIT_"):
        if "CRYSTAL" in name or "WARP_PORTAL" in name: return ("CAT_GATHERING", "HP_GATHER_CRYSTAL", 0.88)
        if "ROCK" in name or "METAL" in name or "AXE" in name: return ("CAT_GATHERING", "HP_GATHER_ROCK", 0.92)
        if "TREASURE_BOX" in name: return ("CAT_GATHERING", "HP_GATHER_TREASURE", 0.95)
        if "WATER" in name: return ("CAT_GATHERING", "HP_GATHER_WATER", 0.72)
        if "BARREL" in name or "POT" in name or "TREES" in name or "BONE" in name:
            return ("CAT_GATHERING", "HP_GATHER_WOOD", 0.82)
        if "GRASS" in name or "MASHROOM" in name or "BUG_NET" in name or "FRUITES" in name:
            return ("CAT_GATHERING", "HP_GATHER_SOFT", 0.65)
        if "SICKLE" in name: return ("CAT_GATHERING", "HP_SWING_LIGHT", 0.78)
        return ("CAT_GATHERING", "HP_GATHER_WOOD", 0.75)

    if name.startswith("SE_MOV_"):
        if "CLOTH_" in name or "METAL_WALK" in name or "METAL_RUN" in name or "ENEMY_" in name:
            return ("CAT_NONE", "HP_NONE", 0.0)
        if "SLINGSHOT01" in name: return ("CAT_GATHERING", "HP_SLINGSHOT_PULL", 0.65)
        if "SLINGSHOT02" in name or "SLINGSHOT03" in name: return ("CAT_GATHERING", "HP_SLINGSHOT_FIRE", 0.85)
        if "FISHING01" in name: return ("CAT_GATHERING", "HP_FISHING_CAST", 0.70)
        if "FISHING02" in name or "FISHING03" in name: return ("CAT_GATHERING", "HP_FISHING_BITE", 0.85)
        if "FISHING04" in name or "FISHING05" in name: return ("CAT_GATHERING", "HP_FISHING_REEL", 0.80)
        if "JUMP_STRONG" in name: return ("CAT_GATHERING", "HP_JUMP", 0.68)
        if "JUMP" in name: return ("CAT_GATHERING", "HP_JUMP", 0.48)
        if "LAND" in name: return ("CAT_GATHERING", "HP_LAND", 0.62)
        if "HAMMER" in name or "PICKAXE" in name: return ("CAT_GATHERING", "HP_SWING_HEAVY", 0.84)
        if "SICKLE" in name or "WAND" in name or "BUG_NET" in name or "GATHER" in name:
            return ("CAT_GATHERING", "HP_SWING_LIGHT", 0.60)
        if "CHARGE" in name or "HOLDING" in name: return ("CAT_GATHERING", "HP_MAGIC_CHARGE", 0.55)
        if "DOWN_BIG" in name or "IMPACT03" in name or "IMPACT04" in name:
            return ("CAT_COMBAT_HIT", "HP_HIT_HEAVY", 0.92)
        if "IMPACT" in name or "PUNCH" in name or "KICK_STRONG" in name or "DOWN" in name:
            return ("CAT_COMBAT_HIT", "HP_HIT_MEDIUM", 0.78)
        if "KICK" in name or "SWING_LONG" in name or "SWING_MIDDLE" in name:
            return ("CAT_COMBAT_HIT", "HP_SWING_HEAVY", 0.62)
        if "SWING" in name: return ("CAT_COMBAT_HIT", "HP_SWING_LIGHT", 0.48)
        return ("CAT_GATHERING", "HP_SWING_LIGHT", 0.45)

    if name.startswith("SE_BSY_"):
        if "CRITICAL" in name: return ("CAT_COMBAT_HIT", "HP_HIT_CRITICAL", 1.00)
        if "TWIN_ACTION" in name or "MULTIACTION" in name: return ("CAT_COMBAT_SKILL", "HP_TWIN_ACTION", 0.88)
        if "TPMAX" in name or "DGMAX" in name: return ("CAT_COMBAT_SKILL", "HP_DUAL_TRIGGER_CHARGE", 0.85)
        if "BATTLE_START" in name: return ("CAT_COMBAT_SKILL", "HP_BATTLE_START", 0.82)
        if "ENEMYDOWN" in name: return ("CAT_COMBAT_HIT", "HP_HIT_HEAVY", 0.86)
        if "LVUP" in name or "RAREDROP" in name: return ("CAT_UI", "HP_LEVEL_UP", 0.88)
        if "CANCEL" in name: return ("CAT_UI", "HP_UI_CANCEL", 0.36)
        if "CLICK" in name or "COMMAND_SELECT" in name or "SWITCH" in name or "TAB" in name:
            return ("CAT_UI", "HP_UI_CLICK", 0.32)
        if "TPBONUS" in name or "LV_GAUGEMAX" in name: return ("CAT_UI", "HP_UI_CONFIRM", 0.55)
        return ("CAT_UI", "HP_UI_CLICK", 0.30)

    if name.startswith("SE_BAL_"):
        if "HIGH_FIVE" in name: return ("CAT_COMBAT_SKILL", "HP_HIGH_FIVE", 0.88)
        if "SUPPORT_GUARD" in name: return ("CAT_COMBAT_HIT", "HP_SUPPORT_GUARD", 0.95)
        if "GUARD" in name or "SHIELD" in name: return ("CAT_COMBAT_HIT", "HP_GUARD_BLOCK", 0.85)
        if "TWIN_ACTION" in name: return ("CAT_COMBAT_SKILL", "HP_TWIN_ACTION", 0.88)
        if any(k in name for k in ("BIG_BLUST", "SHINING_EXPLOSION", "DTLD_EXPLOSION", "DTOD_EXPLOSION", "REFERUN_EXPLOSION", "STARLY_COMET", "ORIGIN_STORM", "END_FLASHPOINT", "GOD_LOST", "GIANT_BARREL_FIRE")):
            return ("CAT_COMBAT_SKILL", "HP_DUAL_TRIGGER_CLIMAX", 1.00)
        if "EXPLOSION" in name or "FIREWORKS" in name or "SLUM" in name or "COLLISION" in name or "GIANT_BARREL_LANDING" in name:
            return ("CAT_COMBAT_SKILL", "HP_EXPLOSION_BIG", 0.98)
        if any(k in name for k in ("FLAME", "FIRE", "CRAFT")):
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_FIRE", 0.90)
        if any(k in name for k in ("REFERUN", "ICE", "ICICLE")):
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_ICE", 0.86)
        if any(k in name for k in ("DONNER", "DONAR", "THUN", "LIGHTNING")):
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_THUNDER", 0.92)
        if any(k in name for k in ("LUFT", "WIND", "STORM")):
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_WIND", 0.84)
        if "HEAL" in name or "REVIVAL" in name or "HEAVEN_CLEAN" in name:
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_HEAL", 0.65)
        if "BUFF" in name: return ("CAT_COMBAT_SKILL", "HP_MAGIC_BUFF", 0.62)
        if "DEBUFF" in name: return ("CAT_COMBAT_SKILL", "HP_MAGIC_DEBUFF", 0.66)
        if any(k in name for k in ("CHARGE", "AURA", "CIRCLE", "SHINING", "APPEARANCE", "MIX", "RISE", "COMBINE", "HOLY_WORLD")):
            return ("CAT_COMBAT_SKILL", "HP_DUAL_TRIGGER_CHARGE", 0.78)
        if "HIT04" in name or "HIT03" in name or "STAB" in name or "SLASH" in name or "PUNCH" in name or "SNIPE" in name:
            return ("CAT_COMBAT_HIT", "HP_HIT_HEAVY", 0.90)
        if "HIT02" in name or "KICK" in name or "SWING" in name or "HIT" in name:
            return ("CAT_COMBAT_HIT", "HP_HIT_MEDIUM", 0.78)
        if "HIT01" in name or "GRAB" in name or "LOAD" in name or "ITEM_USE" in name:
            return ("CAT_COMBAT_HIT", "HP_HIT_LIGHT", 0.62)
        return ("CAT_COMBAT_SKILL", "HP_EXPLOSION_MED", 0.78)

    if name.startswith("SE_BEN_"):
        if "AURA_BREAK" in name: return ("CAT_COMBAT_SKILL", "HP_AURA_BREAK", 1.00)
        if "AURA_DEPLOY" in name: return ("CAT_COMBAT_SKILL", "HP_AURA_DEPLOY", 0.80)
        if "SUPPORT_GUARD" in name or "GUARD" in name: return ("CAT_COMBAT_HIT", "HP_GUARD_BLOCK", 0.82)
        if "CALL_METEO" in name or "CALAMITY" in name or "HELL_WAVE" in name:
            return ("CAT_COMBAT_SKILL", "HP_EXPLOSION_BIG", 0.98)
        if "LIGHTNING" in name or "THUN" in name or "PLASMA" in name:
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_THUNDER", 0.90)
        if "ICE" in name or "BLIZZARD" in name:
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_ICE", 0.86)
        if "FLUM" in name or "FLARE" in name or "FRAME" in name:
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_FIRE", 0.88)
        if "TORNADE" in name or "TEMPEST" in name or "VORTEX" in name:
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_WIND", 0.85)
        if "HEAL" in name or "REFLESH" in name or "HASTE" in name or "POWER" in name:
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_BUFF", 0.55)
        if "CHANT" in name: return ("CAT_COMBAT_SKILL", "HP_MAGIC_CHARGE", 0.62)
        return ("CAT_COMBAT_SKILL", "HP_EXPLOSION_MED", 0.80)

    if name.startswith("SE_BCH_"):
        if "METEO" in name: return ("CAT_COMBAT_SKILL", "HP_DUAL_TRIGGER_CHARGE", 0.82)
        if "RUSH" in name or "KICK" in name or "CLUB" in name: return ("CAT_COMBAT_HIT", "HP_SWING_HEAVY", 0.70)
        if "WAND" in name or "GUNSET" in name or "SET" in name: return ("CAT_COMBAT_HIT", "HP_SWING_LIGHT", 0.52)
        return ("CAT_NONE", "HP_NONE", 0.0)

    if name.startswith("SE_BSP_"):
        if any(k in name for k in ("EXPLOSION", "SLUM", "CRUSH", "MEGA_PUNCH", "BIG_MAGIC", "METEO", "QUAKE", "BREATH", "ROAR", "BEAM")):
            return ("CAT_COMBAT_SKILL", "HP_EXPLOSION_BIG", 0.94)
        if any(k in name for k in ("THUNDER", "DISCHARGE", "LIGHTNING", "SHOCK")):
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_THUNDER", 0.88)
        if any(k in name for k in ("FIRE", "FLAME", "LAVA", "BURN")):
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_FIRE", 0.86)
        if any(k in name for k in ("ICE", "FROST", "FREEZE", "SNOW")):
            return ("CAT_COMBAT_SKILL", "HP_MAGIC_ICE", 0.84)
        if any(k in name for k in ("FIST", "PUNCH", "THRUST", "CLAW", "BITE", "KICK", "SLASH", "CUTTER", "HIT", "IMPACT", "SLAM")):
            return ("CAT_COMBAT_HIT", "HP_HIT_HEAVY", 0.84)
        if any(k in name for k in ("WIND", "SPIN", "JUMP", "MAGIC")):
            return ("CAT_COMBAT_SKILL", "HP_EXPLOSION_MED", 0.72)
        return ("CAT_COMBAT_SKILL", "HP_HIT_MEDIUM", 0.65)

    if name.startswith("SE_ENV_"):
        if "THUN" in name: return ("CAT_WEATHER", "HP_WEATHER_THUNDER", 0.90)
        if "RAIN_HEAVY" in name: return ("CAT_WEATHER", "HP_WEATHER_RAIN_HEAVY", 0.45)
        if "RAIN_LIGHT" in name or "RAIN_ON" in name: return ("CAT_WEATHER", "HP_WEATHER_RAIN_SOFT", 0.28)
        return ("CAT_NONE", "HP_NONE", 0.0)

    if name.startswith("SE_OBJ_"):
        if "LIGHTNING" in name: return ("CAT_WEATHER", "HP_WEATHER_THUNDER", 0.92)
        if "ELECTRIFIED" in name: return ("CAT_WEATHER", "HP_MAGIC_THUNDER", 0.55)
        if "LAVAFALL" in name or "LAVA" in name: return ("CAT_WEATHER", "HP_WEATHER_RAIN_HEAVY", 0.35)
        return ("CAT_NONE", "HP_NONE", 0.0)

    if name.startswith("SE_SYS_"):
        if any(k in name for k in ("CHANGE_SUN", "CHANGE_CLOUD", "CHANGE_RAIN", "CHANGE_THUNDER", "CHANGE_SNOW", "WEATHER_CHANGE")):
            return ("CAT_WEATHER", "HP_WEATHER_SWITCH", 0.82)
        if "ENCOUNT" in name or "CUT_IN" in name: return ("CAT_COMBAT_SKILL", "HP_BATTLE_START", 0.85)
        if "ENEMY_FOUND" in name: return ("CAT_COMBAT_SKILL", "HP_UI_CONFIRM", 0.72)
        if "LARGE_GATHER" in name: return ("CAT_GATHERING", "HP_GATHER_TREASURE", 0.86)
        if "GATHER0" in name: return ("CAT_GATHERING", "HP_GATHER_SOFT", 0.62)
        if "TENT_OPEN" in name: return ("CAT_GATHERING", "HP_GATHER_WOOD", 0.58)
        if "VALVE" in name: return ("CAT_GATHERING", "HP_GATHER_ROCK", 0.68)
        if "GONDOLA" in name: return ("CAT_EVENT", "HP_LAND", 0.65)
        if "DUPLICATE_START" in name: return ("CAT_ALCHEMY", "HP_MIX_LINK", 0.72)
        if "FISH_WAVES" in name: return ("CAT_GATHERING", "HP_FISHING_BITE", 0.72)
        if "SLIDE_LOOP" in name: return ("CAT_FOOTSTEP", "HP_FOOT_SLIDE", 0.42)
        if "RECIPE_COMPLETE" in name or "QUEST_COMPLETE" in name or "QUEST_ACHIEVE" in name or "SKILL_GET" in name:
            return ("CAT_UI", "HP_UI_QUEST", 0.82)
        if any(k in name for k in ("RECIPE_IDEA", "NEW_ITEM", "STELA_OPEN", "DUPLICATE_END", "QUEST_ORDER", "RESEARCH_QUEST", "QUEST_UPDATE", "SUPPLY")):
            return ("CAT_UI", "HP_UI_CONFIRM", 0.65)
        if "DISABLE" in name or "BUZZER" in name or "QUEST_DISCARD" in name: return ("CAT_UI", "HP_UI_CANCEL", 0.50)
        if "CANCEL" in name: return ("CAT_UI", "HP_UI_CANCEL", 0.34)
        if any(k in name for k in ("CLICK", "CURSOR", "PAGE", "TAB", "WINDOW", "SUBMENU", "CHECK", "LOCK", "SHOPPING")):
            return ("CAT_UI", "HP_UI_CLICK", 0.30)
        if "GAUGE_UP" in name or "GAUGE_DOWN" in name or "COUNTDOWN" in name:
            return ("CAT_GATHERING", "HP_UI_CLICK", 0.45)
        return ("CAT_NONE", "HP_NONE", 0.0)

    if name.startswith("SE_EV2_"):
        if "EARTHQUAKE" in name or "ROARTING" in name: return ("CAT_EVENT", "HP_EARTHQUAKE", 0.95)
        if "EXPLOSION" in name: return ("CAT_EVENT", "HP_EXPLOSION_BIG", 0.95)
        if "TWILIGHT_PRISM" in name: return ("CAT_EVENT", "HP_DUAL_TRIGGER_CLIMAX", 0.95)
        if "GLASS_RAIN" in name: return ("CAT_EVENT", "HP_AURA_BREAK", 0.85)
        if "BLACK_WAVE" in name or "PUNI_ROCKET" in name: return ("CAT_EVENT", "HP_EXPLOSION_MED", 0.85)
        if "FLASH_BIG" in name: return ("CAT_EVENT", "HP_DUAL_TRIGGER_CHARGE", 0.90)
        if "FLASH" in name: return ("CAT_EVENT", "HP_DUAL_TRIGGER_CHARGE", 0.72)
        if "AURA2" in name or "POWER" in name: return ("CAT_EVENT", "HP_AURA_DEPLOY", 0.78)
        if "DIFFERENT_SPACE" in name: return ("CAT_EVENT", "HP_WEATHER_SWITCH", 0.82)
        if "SUCTION" in name: return ("CAT_EVENT", "HP_MAGIC_WIND", 0.75)
        if "CORE" in name: return ("CAT_EVENT", "HP_MAGIC_HEAL", 0.72)
        if "BREAK_STONE" in name: return ("CAT_EVENT", "HP_GATHER_ROCK", 0.88)
        if "GIMMICK" in name: return ("CAT_EVENT", "HP_MIX_LINK", 0.70)
        if "BOIL" in name: return ("CAT_EVENT", "HP_MIX_POT_STIR", 0.60)
        if "KNOCK" in name: return ("CAT_EVENT", "HP_FOOT_WOOD", 0.65)
        if "CLOSE_STRONG" in name: return ("CAT_EVENT", "HP_LAND", 0.78)
        if any(k in name for k in ("SWORD", "SLASH", "FIRE", "FLAME", "DORAGON", "MONSTER", "BATTLE", "GOLEM_FIST", "SHOCK")):
            return ("CAT_EVENT", "HP_HIT_HEAVY", 0.85)
        if "DOOR" in name or "CANE" in name or "HOLE" in name:
            return ("CAT_EVENT", "HP_HIT_MEDIUM", 0.65)
        return ("CAT_NONE", "HP_NONE", 0.0)

    if name.startswith("SE_ETC_"):
        if "MAP_CLEAR" in name: return ("CAT_UI", "HP_UI_QUEST", 0.80)
        if "PRESS_START" in name or "PHOTO_MODE" in name: return ("CAT_UI", "HP_UI_CONFIRM", 0.55)
        return ("CAT_NONE", "HP_NONE", 0.0)

    return ("CAT_NONE", "HP_NONE", 0.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--input", required=True, help="Path to JSON [[se_id, se_name], ...]")
    ap.add_argument("--output", default=os.path.join("src", "se_catalog.h"))
    args = ap.parse_args()

    with open(args.input, "r", encoding="utf-8") as f:
        entries = json.load(f)

    presets = [
        "HP_NONE",
        "HP_UI_CLICK", "HP_UI_CANCEL", "HP_UI_CONFIRM", "HP_UI_QUEST",
        "HP_FOOT_GRASS", "HP_FOOT_STONE", "HP_FOOT_WATER", "HP_FOOT_WOOD", "HP_FOOT_SNOW", "HP_FOOT_SAND", "HP_FOOT_METAL", "HP_FOOT_SLIDE",
        "HP_JUMP", "HP_LAND", "HP_SWING_LIGHT", "HP_SWING_HEAVY",
        "HP_GATHER_SOFT", "HP_GATHER_ROCK", "HP_GATHER_CRYSTAL", "HP_GATHER_WOOD", "HP_GATHER_WATER", "HP_GATHER_TREASURE",
        "HP_SLINGSHOT_PULL", "HP_SLINGSHOT_FIRE", "HP_FISHING_CAST", "HP_FISHING_BITE", "HP_FISHING_REEL",
        "HP_MIX_PUT", "HP_MIX_ROTATE", "HP_MIX_LINK", "HP_MIX_LVUP", "HP_MIX_POT_STIR", "HP_MIX_COOP", "HP_MIX_COMPLETE", "HP_MIX_GREAT_SUCCESS",
        "HP_HIT_LIGHT", "HP_HIT_MEDIUM", "HP_HIT_HEAVY", "HP_HIT_CRITICAL",
        "HP_GUARD_BLOCK", "HP_SUPPORT_GUARD",
        "HP_EXPLOSION_MED", "HP_EXPLOSION_BIG",
        "HP_MAGIC_FIRE", "HP_MAGIC_ICE", "HP_MAGIC_THUNDER", "HP_MAGIC_WIND", "HP_MAGIC_HEAL", "HP_MAGIC_BUFF", "HP_MAGIC_DEBUFF", "HP_MAGIC_CHARGE",
        "HP_AURA_DEPLOY", "HP_AURA_BREAK",
        "HP_TWIN_ACTION", "HP_DUAL_TRIGGER_CHARGE", "HP_DUAL_TRIGGER_CLIMAX", "HP_HIGH_FIVE",
        "HP_WEATHER_RAIN_SOFT", "HP_WEATHER_RAIN_HEAVY", "HP_WEATHER_THUNDER", "HP_WEATHER_SWITCH",
        "HP_EARTHQUAKE", "HP_BATTLE_START", "HP_LEVEL_UP",
        "HP_COUNT",
    ]

    lines = [
        "#pragma once",
        "#include <cstdint>",
        "",
        "namespace s2ds {",
        "",
        "enum EventCategory : uint8_t {",
        "    CAT_NONE = 0,",
        "    CAT_COMBAT_HIT = 1,",
        "    CAT_COMBAT_SKILL = 2,",
        "    CAT_ALCHEMY = 3,",
        "    CAT_GATHERING = 4,",
        "    CAT_FOOTSTEP = 5,",
        "    CAT_WEATHER = 6,",
        "    CAT_UI = 7,",
        "    CAT_EVENT = 8,",
        "    CAT_COUNT = 9",
        "};",
        "",
        "enum HapticPreset : uint8_t {",
    ]
    for i, p in enumerate(presets):
        lines.append(f"    {p} = {i},")
    lines += [
        "};",
        "",
        "struct SeEntry {",
        "    const char* name;",
        "    EventCategory category;",
        "    HapticPreset preset;",
        "    float baseGain;",
        "};",
        "",
        f"static constexpr int SE_TABLE_COUNT = {len(entries)};",
        "",
        "static const char* const kCategoryNames[CAT_COUNT] = {",
        '    "None", "CombatHit", "CombatSkill", "Alchemy", "Gathering", "Footstep", "Weather", "UI", "Event"',
        "};",
        "",
        "static const char* const kPresetNames[HP_COUNT] = {",
        "    " + ", ".join(f'"{p}"' for p in presets[:-1]),
        "};",
        "",
        "static const SeEntry kSeCatalog[SE_TABLE_COUNT] = {",
    ]
    for idx, name in entries:
        cat, preset, gain = classify(idx, name)
        lines.append(f'    {{"{name}", {cat}, {preset}, {gain:.2f}f}}, // {idx}')
    lines += ["};", "", "} // namespace s2ds"]

    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    with open(args.output, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print(f"Generated {args.output} ({len(entries)} entries)")


if __name__ == "__main__":
    main()
