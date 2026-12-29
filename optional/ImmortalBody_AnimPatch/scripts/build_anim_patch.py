#!/usr/bin/env python3
"""Build mods/ImmortalBody_AnimPatch/ImmortalBody_AnimPatch.mod and .info.

Scans vanilla data files and all active mods listed in data/mods.cfg (preferring
local mods/ over Steam Workshop 233860/, matching Kenshi load behavior), collects
every non-vanilla ANIMATION_FILE reference applied to Greenlander
(17-gamedata.quack) in load order, deduplicates cleanly while preserving exact
StringIDs and (v0, v1, v2) tuples, and emits a native Kenshi FCS v17 partial
RACE override patch for 不灭之躯 (10-ImmortalBody.mod).

No third-party packages or C-drive caches required.
"""

from __future__ import annotations

import pathlib
import struct
import sys
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Tuple
from xml.sax.saxutils import escape as xml_escape

GAME_ROOT = pathlib.Path(r"d:\STEAM\steamapps\common\Kenshi")
DATA_DIR = GAME_ROOT / "data"
MODS_DIR = GAME_ROOT / "mods"
WORKSHOP_DIR = pathlib.Path(r"d:\STEAM\steamapps\workshop\content\233860")

OUT_DIR = MODS_DIR / "ImmortalBody_AnimPatch"
OUT_MOD = OUT_DIR / "ImmortalBody_AnimPatch.mod"
OUT_INFO = OUT_DIR / "_ImmortalBody_AnimPatch.info"

VANILLA_FILES = ("gamedata.base", "Newwworld.mod", "Dialogue.mod", "rebirth.mod")
VANILLA_ORIGINS = {"gamedata.base", "newwworld.mod", "dialogue.mod", "rebirth.mod"}

GREENLANDER_SID = "17-gamedata.quack"
TARGET_RACE_SID = "10-ImmortalBody.mod"
TARGET_RACE_NAME = "不灭之躯"
TARGET_RACE_TYPE = 7  # RACE
ANIMATION_FILE_TYPE = 112  # ANIMATION_FILE
ANIM_REF_CATEGORY = "animation files"

IMMORTAL_MOD_NAME = "ImmortalBody.mod"
SELF_MOD_NAME = "ImmortalBody_AnimPatch.mod"
IMMORTAL_MOD_PATH = MODS_DIR / "ImmortalBody" / IMMORTAL_MOD_NAME

# Native Kenshi FCS v17 header & partial override flags
FILE_TYPE_V17 = 17
FORMAT_VERSION = 1
SAVE_COUNTER = 1
PARTIAL_OVERRIDE_DATA_TYPE = (SAVE_COUNTER << 4) | 0x01  # 0x11, matching MCA/Military craft
DEFAULT_LAST_ID = 10


@dataclass
class ModHeader:
    file_type: int
    version: int
    author: str
    description: str
    dependencies: str
    referenced: str
    header_extra: bytes = b""
    last_id: int = DEFAULT_LAST_ID


@dataclass
class ModRecord:
    inst_cnt: int
    rec_type: int
    rec_id: int
    name: str
    sid: str
    data_type: int
    bools: List[Tuple[str, bool]] = field(default_factory=list)
    floats: List[Tuple[str, float]] = field(default_factory=list)
    ints: List[Tuple[str, int]] = field(default_factory=list)
    vec3s: List[Tuple[str, Tuple[float, float, float]]] = field(default_factory=list)
    vec4s: List[Tuple[str, Tuple[float, float, float, float]]] = field(default_factory=list)
    strings: List[Tuple[str, str]] = field(default_factory=list)
    filenames: List[Tuple[str, str]] = field(default_factory=list)
    refs: List[Tuple[str, List[Tuple[str, Tuple[int, int, int]]]]] = field(default_factory=list)
    insts: List[Tuple[str, str, Tuple[float, float, float], Tuple[float, float, float, float], List[str]]] = field(
        default_factory=list
    )


@dataclass
class AnimFileInfo:
    sid: str
    name: str
    source_mod: str
    mod_path: pathlib.Path
    male_skeleton: str
    female_skeleton: str
    preprocess: Optional[bool]


def read_str(buf: bytes, off: int) -> Tuple[str, int]:
    n = struct.unpack_from("<i", buf, off)[0]
    off += 4
    if n < 0 or off + n > len(buf):
        raise ValueError(f"Invalid string length {n} at offset {off - 4} (len={len(buf)})")
    s = buf[off : off + n].decode("utf-8", errors="replace")
    return s, off + n


def write_str(s: str) -> bytes:
    data = s.encode("utf-8")
    return struct.pack("<i", len(data)) + data


def parse_mod(path: pathlib.Path) -> Tuple[ModHeader, List[ModRecord]]:
    buf = path.read_bytes()
    off = 0
    file_type = struct.unpack_from("<i", buf, off)[0]
    off += 4

    header_extra = b""
    if file_type >= 17:
        hdr_size = struct.unpack_from("<i", buf, off)[0]
        off += 4
        hdr_start = off
        version = struct.unpack_from("<i", buf, off)[0]
        off += 4
        author, off = read_str(buf, off)
        description, off = read_str(buf, off)
        dependencies, off = read_str(buf, off)
        referenced, off = read_str(buf, off)
        hdr_end = hdr_start + hdr_size
        if off > hdr_end or hdr_end > len(buf):
            raise ValueError(f"Invalid v17 header size {hdr_size} in {path}")
        header_extra = buf[off:hdr_end]
        off = hdr_end
    elif file_type == 16:
        version = struct.unpack_from("<i", buf, off)[0]
        off += 4
        author, off = read_str(buf, off)
        description, off = read_str(buf, off)
        dependencies, off = read_str(buf, off)
        referenced, off = read_str(buf, off)
    else:
        raise ValueError(f"Unsupported Kenshi mod file_type {file_type} in {path}")

    last_id, num_records = struct.unpack_from("<ii", buf, off)
    off += 8

    records: List[ModRecord] = []
    for _ in range(num_records):
        inst_cnt, rec_type, rec_id = struct.unpack_from("<iii", buf, off)
        off += 12
        name, off = read_str(buf, off)
        sid, off = read_str(buf, off)
        data_type = struct.unpack_from("<I", buf, off)[0]
        off += 4

        n_bool = struct.unpack_from("<i", buf, off)[0]
        off += 4
        bools: List[Tuple[str, bool]] = []
        for _ in range(n_bool):
            k, off = read_str(buf, off)
            v = struct.unpack_from("<B", buf, off)[0] != 0
            off += 1
            bools.append((k, v))

        n_flt = struct.unpack_from("<i", buf, off)[0]
        off += 4
        floats: List[Tuple[str, float]] = []
        for _ in range(n_flt):
            k, off = read_str(buf, off)
            v = struct.unpack_from("<f", buf, off)[0]
            off += 4
            floats.append((k, v))

        n_int = struct.unpack_from("<i", buf, off)[0]
        off += 4
        ints: List[Tuple[str, int]] = []
        for _ in range(n_int):
            k, off = read_str(buf, off)
            v = struct.unpack_from("<i", buf, off)[0]
            off += 4
            ints.append((k, v))

        n_v3 = struct.unpack_from("<i", buf, off)[0]
        off += 4
        vec3s: List[Tuple[str, Tuple[float, float, float]]] = []
        for _ in range(n_v3):
            k, off = read_str(buf, off)
            v = struct.unpack_from("<3f", buf, off)
            off += 12
            vec3s.append((k, v))

        n_v4 = struct.unpack_from("<i", buf, off)[0]
        off += 4
        vec4s: List[Tuple[str, Tuple[float, float, float, float]]] = []
        for _ in range(n_v4):
            k, off = read_str(buf, off)
            v = struct.unpack_from("<4f", buf, off)
            off += 16
            vec4s.append((k, v))

        n_str = struct.unpack_from("<i", buf, off)[0]
        off += 4
        strings: List[Tuple[str, str]] = []
        for _ in range(n_str):
            k, off = read_str(buf, off)
            v, off = read_str(buf, off)
            strings.append((k, v))

        n_fn = struct.unpack_from("<i", buf, off)[0]
        off += 4
        filenames: List[Tuple[str, str]] = []
        for _ in range(n_fn):
            k, off = read_str(buf, off)
            v, off = read_str(buf, off)
            filenames.append((k, v))

        n_ref_cat = struct.unpack_from("<i", buf, off)[0]
        off += 4
        refs: List[Tuple[str, List[Tuple[str, Tuple[int, int, int]]]]] = []
        for _ in range(n_ref_cat):
            cat, off = read_str(buf, off)
            n_ref = struct.unpack_from("<i", buf, off)[0]
            off += 4
            entries: List[Tuple[str, Tuple[int, int, int]]] = []
            for _ in range(n_ref):
                target, off = read_str(buf, off)
                vals = struct.unpack_from("<3i", buf, off)
                off += 12
                entries.append((target, vals))
            refs.append((cat, entries))

        n_inst = struct.unpack_from("<i", buf, off)[0]
        off += 4
        insts = []
        for _ in range(n_inst):
            iid, off = read_str(buf, off)
            itgt, off = read_str(buf, off)
            pos = struct.unpack_from("<3f", buf, off)
            off += 12
            rot = struct.unpack_from("<4f", buf, off)
            off += 16
            ns = struct.unpack_from("<i", buf, off)[0]
            off += 4
            states: List[str] = []
            for _ in range(ns):
                st, off = read_str(buf, off)
                states.append(st)
            insts.append((iid, itgt, pos, rot, states))

        records.append(
            ModRecord(
                inst_cnt=inst_cnt,
                rec_type=rec_type,
                rec_id=rec_id,
                name=name,
                sid=sid,
                data_type=data_type,
                bools=bools,
                floats=floats,
                ints=ints,
                vec3s=vec3s,
                vec4s=vec4s,
                strings=strings,
                filenames=filenames,
                refs=refs,
                insts=insts,
            )
        )

    if off != len(buf):
        raise AssertionError(
            f"EOF assertion failed for {path}: parsed {off} bytes, file is {len(buf)} bytes "
            f"(tail={buf[off : off + 32].hex(' ')})"
        )

    hdr = ModHeader(
        file_type=file_type,
        version=version,
        author=author,
        description=description,
        dependencies=dependencies,
        referenced=referenced,
        header_extra=header_extra,
        last_id=last_id,
    )
    return hdr, records


def serialize_mod(header: ModHeader, records: List[ModRecord]) -> bytes:
    chunks: List[bytes] = []
    chunks.append(struct.pack("<i", header.file_type))

    hdr_body = (
        struct.pack("<i", header.version)
        + write_str(header.author)
        + write_str(header.description)
        + write_str(header.dependencies)
        + write_str(header.referenced)
    )
    if header.file_type >= 17:
        extra = header.header_extra if header.header_extra else struct.pack("<iiBB", SAVE_COUNTER, 0, 0, 0)
        hdr_body += extra
        chunks.append(struct.pack("<i", len(hdr_body)))
    chunks.append(hdr_body)

    chunks.append(struct.pack("<ii", header.last_id, len(records)))

    for r in records:
        chunks.append(struct.pack("<iii", r.inst_cnt, r.rec_type, r.rec_id))
        chunks.append(write_str(r.name))
        chunks.append(write_str(r.sid))
        chunks.append(struct.pack("<I", r.data_type))

        chunks.append(struct.pack("<i", len(r.bools)))
        for k, v in r.bools:
            chunks.append(write_str(k) + struct.pack("<B", 1 if v else 0))

        chunks.append(struct.pack("<i", len(r.floats)))
        for k, v in r.floats:
            chunks.append(write_str(k) + struct.pack("<f", v))

        chunks.append(struct.pack("<i", len(r.ints)))
        for k, v in r.ints:
            chunks.append(write_str(k) + struct.pack("<i", v))

        chunks.append(struct.pack("<i", len(r.vec3s)))
        for k, v in r.vec3s:
            chunks.append(write_str(k) + struct.pack("<3f", *v))

        chunks.append(struct.pack("<i", len(r.vec4s)))
        for k, v in r.vec4s:
            chunks.append(write_str(k) + struct.pack("<4f", *v))

        chunks.append(struct.pack("<i", len(r.strings)))
        for k, v in r.strings:
            chunks.append(write_str(k) + write_str(v))

        chunks.append(struct.pack("<i", len(r.filenames)))
        for k, v in r.filenames:
            chunks.append(write_str(k) + write_str(v))

        chunks.append(struct.pack("<i", len(r.refs)))
        for cat, entries in r.refs:
            chunks.append(write_str(cat))
            chunks.append(struct.pack("<i", len(entries)))
            for target, vals in entries:
                chunks.append(write_str(target) + struct.pack("<3i", *vals))

        chunks.append(struct.pack("<i", len(r.insts)))
        for iid, itgt, pos, rot, states in r.insts:
            chunks.append(write_str(iid))
            chunks.append(write_str(itgt))
            chunks.append(struct.pack("<3f4f", *pos, *rot))
            chunks.append(struct.pack("<i", len(states)))
            for st in states:
                chunks.append(write_str(st))

    return b"".join(chunks)


def resolve_active_mods() -> List[Tuple[str, pathlib.Path]]:
    local_idx: Dict[str, pathlib.Path] = {}
    if MODS_DIR.exists():
        for p in sorted(MODS_DIR.rglob("*.mod")):
            local_idx.setdefault(p.name.lower(), p)

    ws_idx: Dict[str, pathlib.Path] = {}
    if WORKSHOP_DIR.exists():
        for p in sorted(WORKSHOP_DIR.rglob("*.mod")):
            ws_idx.setdefault(p.name.lower(), p)

    cfg_path = DATA_DIR / "mods.cfg"
    lines = cfg_path.read_text(encoding="utf-8-sig").splitlines()

    resolved: List[Tuple[str, pathlib.Path]] = []
    for raw in lines:
        name = raw.strip()
        if not name:
            continue
        key = name.lower()
        if key == SELF_MOD_NAME.lower():
            continue
        if key in local_idx:
            resolved.append((name, local_idx[key]))
        elif key in ws_idx:
            resolved.append((name, ws_idx[key]))
        else:
            raise FileNotFoundError(f"Active mod listed in mods.cfg not found on disk: {name}")
    return resolved


def is_vanilla_sid(sid: str) -> bool:
    if "-" not in sid:
        return False
    origin = sid.split("-", 1)[1].lower()
    return origin in VANILLA_ORIGINS


def resolve_skeleton_path(raw_path: str, mod_path: pathlib.Path) -> Optional[pathlib.Path]:
    """Resolve a Kenshi ANIMATION_FILE skeleton path inside the owning mod folder."""
    if not raw_path:
        return None
    norm = raw_path.replace("/", "\\").lstrip(".\\")
    parts = norm.split("\\")
    # Standard mod paths look like .\mods\<ModFolder>\<relpath>
    if len(parts) >= 3 and parts[0].lower() == "mods":
        rel = pathlib.Path(*parts[2:])
        cand = mod_path.parent / rel
        if cand.exists():
            return cand
    # Direct relative fallback from game root
    cand_root = GAME_ROOT / norm
    if cand_root.exists():
        return cand_root
    return None


def build_info_xml() -> str:
    title = "不灭之躯 - 全动作包兼容补丁"
    return (
        '<?xml version="1.0"?>\n'
        '<ModData xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" '
        'xmlns:xsd="http://www.w3.org/2001/XMLSchema">\n'
        "  <id>0</id>\n"
        f"  <mod>{xml_escape(OUT_DIR.name)}</mod>\n"
        f"  <title>{xml_escape(title)}</title>\n"
        "  <tags>\n"
        "    <string>Animation</string>\n"
        "    <string>Races</string>\n"
        "  </tags>\n"
        "  <visibility>0</visibility>\n"
        '  <lastUpdate xsi:nil="true" />\n'
        "</ModData>"
    )


def main() -> int:
    active_mods = resolve_active_mods()
    print(f"Active mods in data/mods.cfg (excluding self): {len(active_mods)}")

    anim_files: Dict[str, AnimFileInfo] = {}
    greenlander_refs: List[Tuple[str, Tuple[int, int, int]]] = []
    seen_sids: set[str] = set()
    source_mods_order: List[str] = []
    source_mods_seen: set[str] = set()
    skipped_duplicates: List[Tuple[str, str]] = []
    skipped_vanilla: List[Tuple[str, str]] = []
    mod_bindings: List[Tuple[int, str, List[str]]] = []

    # 1. Scan vanilla files first so vanilla ANIMATION_FILE records are indexed.
    for vname in VANILLA_FILES:
        vpath = DATA_DIR / vname
        _, vrecs = parse_mod(vpath)
        for r in vrecs:
            if r.rec_type == ANIMATION_FILE_TYPE:
                fns = dict(r.filenames)
                bools = dict(r.bools)
                anim_files[r.sid] = AnimFileInfo(
                    sid=r.sid,
                    name=r.name,
                    source_mod=vname,
                    mod_path=vpath,
                    male_skeleton=fns.get("male animation", ""),
                    female_skeleton=fns.get("female animation", ""),
                    preprocess=bools.get("preprocess"),
                )

    # 2. Scan all active mods in load order.
    for load_idx, (mod_name, mod_path) in enumerate(active_mods):
        if mod_name.lower() == IMMORTAL_MOD_NAME.lower():
            continue
        _, recs = parse_mod(mod_path)
        added_from_mod: List[str] = []
        for r in recs:
            if r.rec_type == ANIMATION_FILE_TYPE:
                fns = dict(r.filenames)
                bools = dict(r.bools)
                anim_files[r.sid] = AnimFileInfo(
                    sid=r.sid,
                    name=r.name,
                    source_mod=mod_name,
                    mod_path=mod_path,
                    male_skeleton=fns.get("male animation", ""),
                    female_skeleton=fns.get("female animation", ""),
                    preprocess=bools.get("preprocess"),
                )
            if r.rec_type == TARGET_RACE_TYPE and r.sid == GREENLANDER_SID:
                for cat, entries in r.refs:
                    if cat != ANIM_REF_CATEGORY:
                        continue
                    for target_sid, vals in entries:
                        if is_vanilla_sid(target_sid):
                            skipped_vanilla.append((mod_name, target_sid))
                            continue
                        if target_sid in seen_sids:
                            skipped_duplicates.append((mod_name, target_sid))
                            continue
                        seen_sids.add(target_sid)
                        greenlander_refs.append((target_sid, vals))
                        added_from_mod.append(target_sid)
                        if mod_name not in source_mods_seen:
                            source_mods_seen.add(mod_name)
                            source_mods_order.append(mod_name)
        if added_from_mod:
            mod_bindings.append((load_idx, mod_name, added_from_mod))

    if not greenlander_refs:
        raise RuntimeError("No non-vanilla ANIMATION_FILE references found on Greenlander (17-gamedata.quack)!")

    # 3. Verify every bound ANIMATION_FILE exists in active mod list & skeletons exist on disk.
    print(f"\nGreenlander animation source mods ({len(source_mods_order)}):")
    for load_idx, mod_name, sids in mod_bindings:
        print(f"  [{load_idx:2d}] {mod_name} -> {len(sids)} ANIMATION_FILE(s)")

    print(f"\nBound ANIMATION_FILE entries ({len(greenlander_refs)}):")
    missing_refs: List[str] = []
    missing_skeletons: List[str] = []
    referenced_owner_mods: List[str] = []
    referenced_owner_seen: set[str] = set()

    for i, (sid, vals) in enumerate(greenlander_refs, 1):
        info = anim_files.get(sid)
        if info is None:
            missing_refs.append(sid)
            print(f"  {i:2d}. [MISSING] {sid} {vals}")
            continue
        if info.source_mod not in referenced_owner_seen:
            referenced_owner_seen.add(info.source_mod)
            referenced_owner_mods.append(info.source_mod)
        m_ok = resolve_skeleton_path(info.male_skeleton, info.mod_path) if info.male_skeleton else None
        f_ok = resolve_skeleton_path(info.female_skeleton, info.mod_path) if info.female_skeleton else None
        if info.male_skeleton and m_ok is None:
            missing_skeletons.append(f"{sid} male={info.male_skeleton}")
        if info.female_skeleton and f_ok is None:
            missing_skeletons.append(f"{sid} female={info.female_skeleton}")
        print(
            f"  {i:2d}. {sid:40s} vals={vals} name={info.name!r} "
            f"owner={info.source_mod} skel=(M:{'OK' if m_ok else 'NONE'}, F:{'OK' if f_ok else 'NONE'})"
        )

    if missing_refs:
        raise RuntimeError(f"Broken ANIMATION_FILE StringID(s): {missing_refs}")
    if missing_skeletons:
        raise RuntimeError(f"Missing .skeleton file(s) on disk: {missing_skeletons}")

    # Report non-Greenlander non-empty ANIMATION_FILEs for transparency.
    bound_set = {sid for sid, _ in greenlander_refs}
    other_nonempty = [
        info
        for sid, info in sorted(anim_files.items())
        if sid not in bound_set
        and not is_vanilla_sid(sid)
        and (info.male_skeleton or info.female_skeleton)
    ]
    if other_nonempty:
        print(f"\nNon-Greenlander active ANIMATION_FILEs intentionally NOT bound ({len(other_nonempty)}):")
        for info in other_nonempty:
            print(f"  - {info.sid} ({info.name!r}) from {info.source_mod} [M={info.male_skeleton!r}, F={info.female_skeleton!r}]")

    if skipped_duplicates:
        print(f"\nDeduplicated refs: {skipped_duplicates}")
    if skipped_vanilla:
        print(f"\nSkipped vanilla refs: {skipped_vanilla}")

    # 4. Build v17 header + partial RACE override record (mirrors Jetstream Sam MCA.mod).
    # Keep ImmortalBody.mod in dependencies and all owning animation mods in referenced.
    desc = (
        "为种族【不灭之躯】(10-ImmortalBody.mod) 绑定当前加载列表中所有作用于绿地人 "
        "(17-gamedata.quack) 的非原版战斗动作包动画文件，需置于所有动作包及 ImmortalBody.mod 之后加载。"
    )
    header = ModHeader(
        file_type=FILE_TYPE_V17,
        version=FORMAT_VERSION,
        author="LocalPatch",
        description=desc,
        dependencies=IMMORTAL_MOD_NAME,
        referenced=",".join(referenced_owner_mods),
        header_extra=struct.pack("<iiBB", SAVE_COUNTER, 0, 0, 0),
        last_id=DEFAULT_LAST_ID,
    )
    race_override = ModRecord(
        inst_cnt=0,
        rec_type=TARGET_RACE_TYPE,
        rec_id=0,
        name=TARGET_RACE_NAME,
        sid=TARGET_RACE_SID,
        data_type=PARTIAL_OVERRIDE_DATA_TYPE,
        refs=[(ANIM_REF_CATEGORY, greenlander_refs)],
    )

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    raw = serialize_mod(header, [race_override])
    OUT_MOD.write_bytes(raw)
    OUT_INFO.write_text(build_info_xml(), encoding="utf-8", newline="\r\n")

    # 5. Strict round-trip verification + EOF assertion.
    rt_hdr, rt_recs = parse_mod(OUT_MOD)
    rt_raw = serialize_mod(rt_hdr, rt_recs)
    assert rt_raw == raw, "Round-trip binary mismatch!"
    assert rt_hdr.file_type == FILE_TYPE_V17
    assert rt_hdr.version == FORMAT_VERSION
    assert rt_hdr.dependencies == IMMORTAL_MOD_NAME
    assert rt_hdr.referenced.split(",") == referenced_owner_mods
    assert len(rt_recs) == 1
    r0 = rt_recs[0]
    assert r0.rec_type == TARGET_RACE_TYPE
    assert r0.sid == TARGET_RACE_SID
    assert r0.name == TARGET_RACE_NAME
    assert r0.data_type == PARTIAL_OVERRIDE_DATA_TYPE
    assert len(r0.refs) == 1 and r0.refs[0][0] == ANIM_REF_CATEGORY
    assert r0.refs[0][1] == greenlander_refs
    for sid, _ in r0.refs[0][1]:
        assert sid in anim_files and not is_vanilla_sid(sid), f"Invalid ref after round-trip: {sid}"

    # 6. Optional target RACE existence check if ImmortalBody.mod is already built.
    if IMMORTAL_MOD_PATH.exists():
        _, ib_recs = parse_mod(IMMORTAL_MOD_PATH)
        matches = [r for r in ib_recs if r.rec_type == TARGET_RACE_TYPE and r.sid == TARGET_RACE_SID]
        assert len(matches) == 1, f"Expected 1 RACE {TARGET_RACE_SID} in {IMMORTAL_MOD_PATH}, got {len(matches)}"
        assert matches[0].name == TARGET_RACE_NAME, (
            f"Race name mismatch: expected {TARGET_RACE_NAME!r}, got {matches[0].name!r}"
        )
        print(f"\nVerified target RACE exists in {IMMORTAL_MOD_PATH}: {matches[0].sid} ({matches[0].name})")
    else:
        print(f"\nNote: {IMMORTAL_MOD_PATH} not present yet (will verify once @race-mod writes it).")

    print(f"\nSUCCESS: Wrote {OUT_MOD} ({len(raw)} bytes) and {OUT_INFO}")
    print(f"  file_type    : v{rt_hdr.file_type}")
    print(f"  dependencies : {rt_hdr.dependencies}")
    print(f"  referenced   : {rt_hdr.referenced}")
    print(f"  record       : RACE (type {r0.rec_type}) {r0.sid} ({r0.name}) data_type={hex(r0.data_type)}")
    print(f"  anim refs    : {len(r0.refs[0][1])} (round-trip EOF + byte-exact PASS)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
