#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Reproducible generator for ImmortalBody.mod and _ImmortalBody.info.

Reads vanilla Kenshi data files (gamedata.base, Newwworld.mod, Dialogue.mod,
rebirth.mod) plus fcs.def / fcs_enums.def (for validation), and emits a v16
Kenshi binary mod matching Dragonborn.mod / BLADE OF WIND.mod layout with
strict round-trip EOF and StringID reference verification.
"""

from __future__ import annotations

import os
import struct
import sys
from typing import Dict, List, Tuple, Any

KENSHI_ROOT = r"d:\STEAM\steamapps\common\Kenshi"
DATA_DIR = os.path.join(KENSHI_ROOT, "data")
OUT_DIR = os.path.join(KENSHI_ROOT, "mods", "ImmortalBody")
OUT_MOD = os.path.join(OUT_DIR, "ImmortalBody.mod")
OUT_INFO = os.path.join(OUT_DIR, "_ImmortalBody.info")

VANILLA_FILES = [
    "gamedata.base",
    "Newwworld.mod",
    "Dialogue.mod",
    "rebirth.mod",
]

MOD_FILE = "ImmortalBody.mod"
MOD_VERSION = 16
MOD_TYPE = 1
MOD_AUTHOR = "ImmortalBody"
MOD_DESCRIPTION = (
    "不灭之躯（ImmortalBody）种族 Mod：独立种族组与开局，纯绿洲人外观，"
    "全部位150血、四气候免疫、可食生肉/腐肉、自愈极速、不流血、兼容绿洲人对话与装备。"
)

# Record type constants (verified from forgotten construction set.exe itemType enum)
TYPE_CHARACTER = 1
TYPE_ARMOUR = 3
TYPE_ITEM = 4
TYPE_RACE = 7
TYPE_DIALOGUE = 18
TYPE_DIALOGUE_LINE = 19
TYPE_SQUAD_TEMPLATE = 52
TYPE_NEW_GAME_STARTOFF = 64
TYPE_RACE_GROUP = 100

# v16 record flags (matching Dragonborn.mod / BLADE OF WIND.mod / Fix_GAM_Unarmed.mod)
FLAG_OVERRIDE = 0x80000001  # MODIFIED (additive reflist merge, no rename)
FLAG_NEW = 0x80000002       # RENAMED/NEW

# Verified StatsEnumerated values (from forgotten construction set.exe)
STAT_NONE = 0
STAT_MELEE_ATTACK = 2
STAT_SCIENCE = 4
STAT_SMITHING_WEAPON = 7
STAT_SMITHING_ARMOUR = 8
STAT_MEDIC = 9
STAT_ATHLETICS = 17
STAT_TOUGHNESS = 21

# Verified WeatherAffecting values (from forgotten construction set.exe)
WA_DUSTSTORM = 1
WA_ACID = 2
WA_BURNING = 3
WA_GAS = 4

# Core vanilla StringIDs
SID_GREENLANDER = "17-gamedata.quack"
SID_SCORCHLANDER = "18019-gamedata.base"
SID_RAW_MEAT = "42243-rebirth.mod"
SID_FOUL_RAW_MEAT = "50567-rebirth.mod"
SID_WANDERER_START = "1980-gamedata.base"
SID_WANDERER_SQUAD = "45550-gamedata.base"
SID_WANDERER_CHAR = "1533662-rebirth.mod"
SID_THE_HUB = "18919-Newwworld.mod"

# Vanilla starts with force race containing Greenlander
FORCE_RACE_STARTS = [
    "1532934-rebirth.mod",  # The Slaves
    "1533582-rebirth.mod",  # Holy Nation Citizen
]

# Vanilla ARMOUR allowlist records restricting to Greenlander (races, NOT races exclude)
GREENLANDER_ARMOURS = [
    "2167-gamedata.base",  # Cap
    "2164-gamedata.base",  # Wool Hat
    "2224-chris_r.mod",    # Hachigane
    "2223-chris_r.mod",    # Side-Angle Hachigane
]

# New record IDs & StringIDs
ID_RACE = 10
ID_RACE_GROUP = 11
ID_GAME_START = 12
ID_SQUAD = 13
ID_CHAR = 14

SID_RACE = f"{ID_RACE}-{MOD_FILE}"
SID_RACE_GROUP = f"{ID_RACE_GROUP}-{MOD_FILE}"
SID_GAME_START = f"{ID_GAME_START}-{MOD_FILE}"
SID_SQUAD = f"{ID_SQUAD}-{MOD_FILE}"
SID_CHAR = f"{ID_CHAR}-{MOD_FILE}"

RACE_NAME = "不灭之躯"
RACE_DESCRIPTION = (
    "万劫不灭的躯体。主血量低于50%则获得50%近战吸血。免疫远程伤害。3秒内，各肢体受到的伤害不超过30%HP。"
    "身体时刻处在【生】【恒】【春】之一的状态，每次受到伤害则按顺序切换。"
    "生：反弹自身受到的等量伤害。恒：受到的伤害转化为生命恢复。"
    "春：临时增加5%每秒的生命回复、10%的近战伤害，可叠加，10秒内未受到攻击则后续每秒削减总体增益的10%。"
    "每轮转3次，令下一次攻击伤害额外增加100%，且造成的伤害恢复至全肢体。"
)


# ---------------------------------------------------------------------------
# Binary reader / writer for Kenshi .mod / .base files
# ---------------------------------------------------------------------------

def _read_str(buf: bytes, off: int) -> Tuple[str, int]:
    (length,) = struct.unpack_from("<i", buf, off)
    off += 4
    text = buf[off : off + length].decode("utf-8")
    return text, off + length


def _write_str(out: bytearray, s: str) -> None:
    raw = s.encode("utf-8")
    out.extend(struct.pack("<i", len(raw)))
    out.extend(raw)


def read_mod(path: str) -> Dict[str, Any]:
    with open(path, "rb") as f:
        buf = f.read()
    off = 0
    (ver,) = struct.unpack_from("<i", buf, off)
    off += 4
    header: Dict[str, Any] = {"version": ver}
    if ver >= 17:
        (header_len,) = struct.unpack_from("<i", buf, off)
        off += 4
        h_start = off
        (header["type"],) = struct.unpack_from("<i", buf, off)
        off += 4
        header["author"], off = _read_str(buf, off)
        header["description"], off = _read_str(buf, off)
        header["dependencies"], off = _read_str(buf, off)
        header["referenced"], off = _read_str(buf, off)
        header["extra"] = buf[off : h_start + header_len]
        off = h_start + header_len
    else:
        (header["type"],) = struct.unpack_from("<i", buf, off)
        off += 4
        header["author"], off = _read_str(buf, off)
        header["description"], off = _read_str(buf, off)
        header["dependencies"], off = _read_str(buf, off)
        header["referenced"], off = _read_str(buf, off)
        header["extra"] = b""

    last_id, count = struct.unpack_from("<ii", buf, off)
    off += 8
    header["last_id"] = last_id

    records: List[Dict[str, Any]] = []
    for _ in range(count):
        inst_cnt, rec_type, rec_id = struct.unpack_from("<iii", buf, off)
        off += 12
        name, off = _read_str(buf, off)
        string_id, off = _read_str(buf, off)
        (flags,) = struct.unpack_from("<I", buf, off)
        off += 4

        rec: Dict[str, Any] = {
            "inst_count_hdr": inst_cnt,
            "type": rec_type,
            "id": rec_id,
            "name": name,
            "string_id": string_id,
            "flags": flags,
            "src": os.path.basename(path),
        }

        for kname, fmt, sz in [
            ("bools", "<?", 1),
            ("floats", "<f", 4),
            ("ints", "<i", 4),
            ("vec3", "<fff", 12),
            ("vec4", "<ffff", 16),
        ]:
            (cnt,) = struct.unpack_from("<i", buf, off)
            off += 4
            d: Dict[str, Any] = {}
            for _ in range(cnt):
                k, off = _read_str(buf, off)
                val = struct.unpack_from(fmt, buf, off)
                off += sz
                d[k] = val[0] if len(val) == 1 else val
            rec[kname] = d

        for kname in ("strs", "fns"):
            (cnt,) = struct.unpack_from("<i", buf, off)
            off += 4
            d = {}
            for _ in range(cnt):
                k, off = _read_str(buf, off)
                v, off = _read_str(buf, off)
                d[k] = v
            rec[kname] = d

        (num_ref_cats,) = struct.unpack_from("<i", buf, off)
        off += 4
        refs: Dict[str, List[Tuple[str, int, int, int]]] = {}
        for _ in range(num_ref_cats):
            cat, off = _read_str(buf, off)
            (nr,) = struct.unpack_from("<i", buf, off)
            off += 4
            lst: List[Tuple[str, int, int, int]] = []
            for _ in range(nr):
                target, off = _read_str(buf, off)
                v0, v1, v2 = struct.unpack_from("<iii", buf, off)
                off += 12
                lst.append((target, v0, v1, v2))
            refs[cat] = lst
        rec["refs"] = refs

        (num_inst,) = struct.unpack_from("<i", buf, off)
        off += 4
        instances = []
        for _ in range(num_inst):
            iid, off = _read_str(buf, off)
            target, off = _read_str(buf, off)
            pos = struct.unpack_from("<fff", buf, off)
            off += 12
            rot = struct.unpack_from("<ffff", buf, off)
            off += 16
            (ns,) = struct.unpack_from("<i", buf, off)
            off += 4
            states = []
            for _ in range(ns):
                st, off = _read_str(buf, off)
                states.append(st)
            instances.append((iid, target, pos, rot, states))
        rec["instances"] = instances
        records.append(rec)

    if off != len(buf):
        raise AssertionError(f"EOF mismatch reading {path}: parsed {off} / {len(buf)} bytes")
    return {"header": header, "records": records}


def make_empty_record(
    rec_type: int,
    rec_id: int,
    name: str,
    string_id: str,
    flags: int,
) -> Dict[str, Any]:
    return {
        "type": rec_type,
        "id": rec_id,
        "name": name,
        "string_id": string_id,
        "flags": flags,
        "bools": {},
        "floats": {},
        "ints": {},
        "vec3": {},
        "vec4": {},
        "strs": {},
        "fns": {},
        "refs": {},
        "instances": [],
    }


def write_mod_v16(
    path: str,
    author: str,
    description: str,
    dependencies: str,
    referenced: str,
    last_id: int,
    records: List[Dict[str, Any]],
) -> None:
    out = bytearray()
    out.extend(struct.pack("<ii", MOD_VERSION, MOD_TYPE))
    _write_str(out, author)
    _write_str(out, description)
    _write_str(out, dependencies)
    _write_str(out, referenced)
    out.extend(struct.pack("<ii", last_id, len(records)))

    for r in records:
        instances = r.get("instances", [])
        out.extend(struct.pack("<iii", len(instances), r["type"], r["id"]))
        _write_str(out, r["name"])
        _write_str(out, r["string_id"])
        out.extend(struct.pack("<I", r["flags"]))

        for kname, fmt in (
            ("bools", "<?"),
            ("floats", "<f"),
            ("ints", "<i"),
            ("vec3", "<fff"),
            ("vec4", "<ffff"),
        ):
            items = r.get(kname, {})
            out.extend(struct.pack("<i", len(items)))
            for k, v in items.items():
                _write_str(out, k)
                if isinstance(v, tuple):
                    out.extend(struct.pack(fmt, *v))
                else:
                    out.extend(struct.pack(fmt, v))

        for kname in ("strs", "fns"):
            items = r.get(kname, {})
            out.extend(struct.pack("<i", len(items)))
            for k, v in items.items():
                _write_str(out, k)
                _write_str(out, v)

        refs = r.get("refs", {})
        out.extend(struct.pack("<i", len(refs)))
        for cat, lst in refs.items():
            _write_str(out, cat)
            out.extend(struct.pack("<i", len(lst)))
            for target, v0, v1, v2 in lst:
                _write_str(out, target)
                out.extend(struct.pack("<iii", v0, v1, v2))

        out.extend(struct.pack("<i", len(instances)))
        for iid, target, pos, rot, states in instances:
            _write_str(out, iid)
            _write_str(out, target)
            out.extend(struct.pack("<fff", *pos))
            out.extend(struct.pack("<ffff", *rot))
            out.extend(struct.pack("<i", len(states)))
            for st in states:
                _write_str(out, st)

    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(out)


def merge_records(rec_list: List[Dict[str, Any]]) -> Dict[str, Any]:
    """Merge layered vanilla records in load order (additive reflist deduplication)."""
    merged = make_empty_record(
        rec_list[0]["type"],
        rec_list[-1]["id"],
        rec_list[-1]["name"],
        rec_list[0]["string_id"],
        rec_list[-1]["flags"],
    )
    for r in rec_list:
        merged["name"] = r["name"]
        for kname in ("bools", "floats", "ints", "vec3", "vec4", "strs", "fns"):
            merged[kname].update(r[kname])
        for cat, lst in r["refs"].items():
            bucket = merged["refs"].setdefault(cat, [])
            seen = {t: idx for idx, (t, _, _, _) in enumerate(bucket)}
            for entry in lst:
                t = entry[0]
                if t in seen:
                    bucket[seen[t]] = entry
                else:
                    seen[t] = len(bucket)
                    bucket.append(entry)
    return merged


def write_info_xml(path: str) -> None:
    xml = (
        '<?xml version="1.0"?>\r\n'
        '<ModData xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" '
        'xmlns:xsd="http://www.w3.org/2001/XMLSchema">\r\n'
        '  <id>0</id>\r\n'
        '  <mod>ImmortalBody</mod>\r\n'
        '  <title>ImmortalBody 不灭之躯</title>\r\n'
        '  <tags>\r\n'
        '    <string>Characters</string>\r\n'
        '    <string>Gameplay</string>\r\n'
        '    <string>Races</string>\r\n'
        '  </tags>\r\n'
        '  <visibility>0</visibility>\r\n'
        '  <lastUpdate xsi:nil="true" />\r\n'
        '</ModData>'
    )
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(xml)


def build() -> None:
    # 0. Sanity-check fcs.def and fcs_enums.def exist
    fcs_def = os.path.join(KENSHI_ROOT, "fcs.def")
    fcs_enums = os.path.join(KENSHI_ROOT, "fcs_enums.def")
    assert os.path.isfile(fcs_def), f"Missing {fcs_def}"
    assert os.path.isfile(fcs_enums), f"Missing {fcs_enums}"
    with open(fcs_enums, "r", encoding="utf-8") as f:
        enums_txt = f.read()
    assert "enum RaceSound" in enums_txt and "HUMAN" in enums_txt

    # 1. Read all 4 vanilla files
    vanilla_by_sid: Dict[str, List[Dict[str, Any]]] = {}
    for fname in VANILLA_FILES:
        fpath = os.path.join(DATA_DIR, fname)
        mod = read_mod(fpath)
        print(f"Loaded {fname:14s}: v{mod['header']['version']}, {len(mod['records']):5d} records (EOF OK)")
        for r in mod["records"]:
            vanilla_by_sid.setdefault(r["string_id"], []).append(r)

    assert SID_GREENLANDER in vanilla_by_sid, "Greenlander missing"
    assert SID_SCORCHLANDER in vanilla_by_sid, "Scorchlander missing"
    assert SID_RAW_MEAT in vanilla_by_sid, "Raw Meat missing"
    assert SID_FOUL_RAW_MEAT in vanilla_by_sid, "Foul Raw Meat missing"
    assert SID_WANDERER_START in vanilla_by_sid, "Wanderer start missing"
    assert SID_WANDERER_SQUAD in vanilla_by_sid, "Wanderer squad missing"
    assert SID_WANDERER_CHAR in vanilla_by_sid, "Wanderer character missing"
    assert SID_THE_HUB in vanilla_by_sid, "The Hub missing"

    green = merge_records(vanilla_by_sid[SID_GREENLANDER])
    scorch = merge_records(vanilla_by_sid[SID_SCORCHLANDER])
    wanderer_start = merge_records(vanilla_by_sid[SID_WANDERER_START])
    wanderer_squad = merge_records(vanilla_by_sid[SID_WANDERER_SQUAD])
    wanderer_char = merge_records(vanilla_by_sid[SID_WANDERER_CHAR])

    # Verify Scorchlander special food contains Raw Meat (and we explicitly add Foul Raw Meat per decision #7)
    scorch_food = [t for t, _, _, _ in scorch["refs"].get("special food", [])]
    assert SID_RAW_MEAT in scorch_food, f"Expected {SID_RAW_MEAT} in Scorchlander special food, got {scorch_food}"

    # Verify pure Greenlander heads/hair colors have zero overlap with Scorchlander
    for cat in ("heads male", "heads female", "hair colors"):
        g_set = {t for t, _, _, _ in green["refs"].get(cat, [])}
        s_set = {t for t, _, _, _ in scorch["refs"].get(cat, [])}
        overlap = g_set & s_set
        assert not overlap, f"Unexpected Greenlander/Scorchlander overlap in {cat}: {overlap}"

    # 2. Build RACE record: 10-ImmortalBody.mod (不灭之躯)
    race = make_empty_record(TYPE_RACE, ID_RACE, RACE_NAME, SID_RACE, FLAG_NEW)
    race["bools"] = dict(green["bools"])
    race["bools"].update({
        "playable": True,
        "single gender": False,
        "swims": True,
        "no hats": False,
        "no shirts": False,
        "no shoes": False,
        "self healing": True,
        "is robot": False,
        "vampiric": False,
    })

    race["floats"] = dict(green["floats"])
    race["floats"].update({
        "heal rate": 10.0,
        "bleed rate": 0.0,
        "hunger rate": 1.0,
        "min blood": 75.0,
        "max blood": 150.0,
        "combat move speed mult": 1.1,
        "strength": 1.1,
        "dexterity": 1.15,
    })

    vanilla_speed_min = int(green["ints"]["speed min skill"])
    vanilla_speed_max = int(green["ints"]["speed max skill"])
    new_speed_min = round(vanilla_speed_min * 1.18)
    new_speed_max = round(vanilla_speed_max * 1.18)
    assert 1.15 <= new_speed_min / vanilla_speed_min <= 1.20
    assert 1.15 <= new_speed_max / vanilla_speed_max <= 1.20

    # Copy non-looped ints from Greenlander; replace stats good/bad and weather immunity cleanly
    race["ints"] = {
        k: v
        for k, v in green["ints"].items()
        if not k.startswith("stats good")
        and not k.startswith("stats bad")
        and not k.startswith("weather immunity")
    }
    race["ints"]["heal stat"] = STAT_MEDIC
    race["ints"]["speed min skill"] = new_speed_min
    race["ints"]["speed max skill"] = new_speed_max
    # All 4 requested weather immunities
    race["ints"]["weather immunity0"] = WA_ACID
    race["ints"]["weather immunity1"] = WA_BURNING
    race["ints"]["weather immunity2"] = WA_GAS
    race["ints"]["weather immunity3"] = WA_DUSTSTORM
    # 7 +20% XP good stats, ZERO bad stats
    race["ints"]["stats good0"] = STAT_MELEE_ATTACK
    race["ints"]["stats good1"] = STAT_TOUGHNESS
    race["ints"]["stats good2"] = STAT_ATHLETICS
    race["ints"]["stats good3"] = STAT_SMITHING_WEAPON
    race["ints"]["stats good4"] = STAT_SMITHING_ARMOUR
    race["ints"]["stats good5"] = STAT_SCIENCE
    race["ints"]["stats good6"] = STAT_MEDIC
    race["ints"]["stats bad0"] = STAT_NONE

    race["strs"] = dict(green["strs"])
    race["strs"]["description"] = RACE_DESCRIPTION
    race["fns"] = dict(green["fns"])

    # Refs: pure Greenlander visuals/anatomy/audio/AI/limbs (NO natural armour, NO animation files)
    copy_ref_cats = (
        "AI Goals",
        "heads male",
        "heads female",
        "hairs",
        "hair colors",
        "limb replacement",
        "severed limbs",
        "fists lv1",
        "fists lv100",
    )
    for cat in copy_ref_cats:
        if cat in green["refs"]:
            race["refs"][cat] = list(green["refs"][cat])

    # Combat anatomy: all 7 Greenlander bodyparts, val0 preserved, val1 = 150 HP
    anatomy = green["refs"].get("combat anatomy", [])
    assert len(anatomy) == 7, f"Expected 7 bodyparts, got {len(anatomy)}"
    race["refs"]["combat anatomy"] = [(t, v0, 150, v2) for (t, v0, _v1, v2) in anatomy]

    # Special food: Raw Meat (Scorchlander) + Foul Raw Meat (per coordinator decision #7)
    race["refs"]["special food"] = [
        (SID_RAW_MEAT, 0, 0, 0),
        (SID_FOUL_RAW_MEAT, 0, 0, 0),
    ]

    # 3. Build independent RACE_GROUP record: 11-ImmortalBody.mod (不灭之躯)
    race_group = make_empty_record(TYPE_RACE_GROUP, ID_RACE_GROUP, RACE_NAME, SID_RACE_GROUP, FLAG_NEW)
    race_group["strs"]["description"] = "万劫不灭的躯体，打到大道都磨灭了。"
    race_group["refs"]["races"] = [(SID_RACE, 0, 0, 0)]

    # 4. Build custom solo Game Start at The Hub: 12 / 13 / 14-ImmortalBody.mod
    game_start = make_empty_record(TYPE_NEW_GAME_STARTOFF, ID_GAME_START, RACE_NAME, SID_GAME_START, FLAG_NEW)
    game_start["bools"] = dict(wanderer_start["bools"])
    game_start["bools"]["force start pos"] = False
    game_start["ints"] = dict(wanderer_start["ints"])
    game_start["ints"]["money"] = 1000
    game_start["strs"] = {
        "description": "你是一名独行旅人，仅携一千猫币与简陋衣物自枢纽镇启程。你所依仗的只有你不灭的身体。",
        "difficulty": "Normal",
        "style": wanderer_start["strs"].get("style", "RPG"),
    }
    game_start["refs"] = {
        "force race": [(SID_RACE, 0, 0, 0)],
        "squad": [(SID_SQUAD, 0, 0, 0)],
        "town": [(SID_THE_HUB, 0, 0, 0)],
    }

    squad = make_empty_record(TYPE_SQUAD_TEMPLATE, ID_SQUAD, f"startoff- {RACE_NAME} squad", SID_SQUAD, FLAG_NEW)
    for kname in ("bools", "floats", "ints", "strs"):
        squad[kname] = dict(wanderer_squad[kname])
    squad["bools"]["dont multiply"] = True
    squad["refs"] = {
        "leader": [(SID_CHAR, 1, 0, 0)],
    }

    char = make_empty_record(TYPE_CHARACTER, ID_CHAR, RACE_NAME, SID_CHAR, FLAG_NEW)
    for kname in ("bools", "floats", "ints", "fns"):
        char[kname] = dict(wanderer_char[kname])
    # Ensure blank/standard starter stats matching Wanderer (combat stats=1, rest=0, randomise=0)
    char["ints"]["combat stats"] = 1
    char["ints"]["ranged stats"] = 0
    char["ints"]["stealth stats"] = 0
    char["ints"]["strength"] = 0
    char["ints"]["unarmed stats"] = 0
    char["ints"]["stats randomise"] = 0
    # Copy only active starter clothing/weapon refs (qty > 0) + AI/dialogue/personality + explicit race
    active_clothing = [entry for entry in wanderer_char["refs"].get("clothing", []) if entry[1] > 0]
    char["refs"] = {
        "clothing": active_clothing,
        "dialogue package player": list(wanderer_char["refs"].get("dialogue package player", [])),
        "personality": list(wanderer_char["refs"].get("personality", [])),
        "race": [(SID_RACE, 0, 0, 0)],
        "weapon level": list(wanderer_char["refs"].get("weapon level", [])),
        "weapons": list(wanderer_char["refs"].get("weapons", [])),
    }

    records: List[Dict[str, Any]] = [race, race_group, game_start, squad, char]

    # 5. Additive partial override: 2 vanilla starts with force race containing Greenlander
    for sid in FORCE_RACE_STARTS:
        assert sid in vanilla_by_sid, f"Missing vanilla start {sid}"
        base = merge_records(vanilla_by_sid[sid])
        assert any(t == SID_GREENLANDER for t, _, _, _ in base["refs"].get("force race", []))
        ov = make_empty_record(base["type"], 0, base["name"], sid, FLAG_OVERRIDE)
        ov["refs"]["force race"] = [(SID_RACE, 0, 0, 0)]
        records.append(ov)

    # 6. Additive partial override: 4 vanilla ARMOUR allowlist records restricting to Greenlander
    for sid in GREENLANDER_ARMOURS:
        assert sid in vanilla_by_sid, f"Missing vanilla armour {sid}"
        base = merge_records(vanilla_by_sid[sid])
        assert base["type"] == TYPE_ARMOUR
        assert any(t == SID_GREENLANDER for t, _, _, _ in base["refs"].get("races", []))
        assert not any(t == SID_GREENLANDER for t, _, _, _ in base["refs"].get("races exclude", []))
        ov = make_empty_record(base["type"], 0, base["name"], sid, FLAG_OVERRIDE)
        ov["refs"]["races"] = [(SID_RACE, 0, 0, 0)]
        records.append(ov)

    # 7. Additive partial override: Option B — 109 vanilla DIALOGUE / DIALOGUE_LINE records
    #    referencing Greenlander (17-gamedata.quack) in 'target race' ONLY.
    #    Zero scalar/text/other-ref overrides for clean merge with Let's Talk / etc.
    target_race_sids: List[str] = []
    seen_target = set()
    for sid, rlist in sorted(vanilla_by_sid.items()):
        rtype = rlist[0]["type"]
        if rtype not in (TYPE_DIALOGUE, TYPE_DIALOGUE_LINE):
            continue
        merged_dlg = merge_records(rlist)
        if any(t == SID_GREENLANDER for t, _, _, _ in merged_dlg["refs"].get("target race", [])):
            if sid not in seen_target:
                seen_target.add(sid)
                target_race_sids.append(sid)

    assert len(target_race_sids) == 109, f"Expected 109 target race dialogue records, got {len(target_race_sids)}"
    dlg_type_counts = {TYPE_DIALOGUE: 0, TYPE_DIALOGUE_LINE: 0}
    for sid in target_race_sids:
        base = merge_records(vanilla_by_sid[sid])
        assert not (base["flags"] & 0x8), f"Unexpected REMOVED flag on {sid}"
        ov = make_empty_record(base["type"], 0, base["name"], sid, FLAG_OVERRIDE)
        ov["refs"]["target race"] = [(SID_RACE, 0, 0, 0)]
        records.append(ov)
        dlg_type_counts[base["type"]] += 1

    # 8. Write ImmortalBody.mod + _ImmortalBody.info
    dependencies = ",".join(VANILLA_FILES)
    write_mod_v16(
        OUT_MOD,
        author=MOD_AUTHOR,
        description=MOD_DESCRIPTION,
        dependencies=dependencies,
        referenced="",
        last_id=ID_CHAR,
        records=records,
    )
    write_info_xml(OUT_INFO)

    # 9. Round-trip EOF verification & full StringID reference integrity check
    parsed = read_mod(OUT_MOD)
    assert len(parsed["records"]) == len(records)
    mod_sids = {r["string_id"] for r in parsed["records"]}
    valid_sids = set(vanilla_by_sid.keys()) | mod_sids

    missing_refs = []
    for r in parsed["records"]:
        for cat, lst in r["refs"].items():
            for target, _v0, _v1, _v2 in lst:
                if target not in valid_sids:
                    missing_refs.append((r["string_id"], cat, target))
    assert not missing_refs, f"Broken StringID references found: {missing_refs}"

    # Verify NO record adds 10-ImmortalBody.mod to 42900-rebirth.mod (Human) or any FACTION (10)
    assert not any(r["string_id"] == "42900-rebirth.mod" for r in parsed["records"])
    assert not any(r["type"] == 10 for r in parsed["records"])

    # Verify dialogue overrides contain ONLY target race ref and ZERO scalar overrides
    dlg_overrides = [r for r in parsed["records"] if r["type"] in (TYPE_DIALOGUE, TYPE_DIALOGUE_LINE)]
    assert len(dlg_overrides) == 109
    for r in dlg_overrides:
        assert r["flags"] == FLAG_OVERRIDE
        for kname in ("bools", "floats", "ints", "vec3", "vec4", "strs", "fns", "instances"):
            assert not r[kname], f"Unexpected {kname} on dialogue override {r['string_id']}"
        assert list(r["refs"].keys()) == ["target race"]
        assert r["refs"]["target race"] == [(SID_RACE, 0, 0, 0)]

    # Summary output
    print(f"\nWrote {OUT_MOD} ({os.path.getsize(OUT_MOD)} bytes) and {OUT_INFO}")
    print(f"Round-trip EOF check: PASSED ({len(parsed['records'])} records, 0 broken StringIDs)")
    print(f"New records (5): {SID_RACE}, {SID_RACE_GROUP}, {SID_GAME_START}, {SID_SQUAD}, {SID_CHAR}")
    print(f"Overrides: {len(FORCE_RACE_STARTS)} GAME_START, {len(GREENLANDER_ARMOURS)} ARMOUR, {len(dlg_overrides)} dialogue ({dlg_type_counts})")
    print(f"Speed: min {vanilla_speed_min} -> {new_speed_min} (+{(new_speed_min/vanilla_speed_min-1)*100:.2f}%), "
          f"max {vanilla_speed_max} -> {new_speed_max} (+{(new_speed_max/vanilla_speed_max-1)*100:.2f}%)")
    print(f"Bodyparts (7): {race['refs']['combat anatomy']}")
    print(f"Special food (2): {race['refs']['special food']}")
    print(f"Weather immunities (4): {[race['ints'][f'weather immunity{i}'] for i in range(4)]}")
    print(f"Stats good (7): {[race['ints'][f'stats good{i}'] for i in range(7)]}, stats bad0: {race['ints']['stats bad0']}")
    print(f"Starter clothing: {char['refs']['clothing']}, weapons: {char['refs']['weapons']}, money: {game_start['ints']['money']}")


if __name__ == "__main__":
    build()
