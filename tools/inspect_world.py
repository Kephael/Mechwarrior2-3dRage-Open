#!/usr/bin/env python3
"""Read-only BWD field observations; labels are byte offsets, not proven semantics."""
import argparse
import collections
import hashlib
import json
import struct
from pathlib import Path


def resources(path):
    data = path.read_bytes()
    assert data[:4] == b"PROJ"
    result = {}
    for directory in range(struct.unpack_from("<H", data, 24)[0]):
        category, index = struct.unpack_from("<4sI", data, 26 + directory * 24)
        if category == b"FREE":
            continue
        category = category.rstrip(b"\0").decode()
        for resource_id in range(struct.unpack_from("<H", data, index + 18)[0]):
            offset, size = struct.unpack_from("<II", data, index + 22 + resource_id * 8)
            if not size:
                continue
            result[category, resource_id] = {
                "category": category, "id": resource_id,
                "name": data[offset + 30:offset + 46].split(b"\0")[0].decode("ascii", "replace"),
                "filename": data[offset + 46:offset + 62].split(b"\0")[0].decode("ascii", "replace"),
                "payload_offset": offset + 62, "payload": data[offset + 62:offset + size]}
    return result


def chunks(resource):
    data = resource["payload"]
    assert data[:4] == b"BWD\0"
    assert struct.unpack_from("<I", data, 4)[0] == len(data)
    offset = 12
    while offset < len(data):
        tag, size = struct.unpack_from("<4sI", data, offset)
        assert size >= 8 and offset + size <= len(data)
        yield {"offset": offset, "absolute_offset": resource["payload_offset"] + offset,
               "tag": tag.rstrip(b"\0").decode(), "size": size,
               "raw": data[offset:offset + size]}
        offset += size


def describe(chunk, archive):
    result = {key: value for key, value in chunk.items() if key != "raw"}
    data = chunk["raw"]
    if chunk["tag"] == "OBJ" and len(data) == 60:
        result["u16_at_8_10_12"] = list(struct.unpack_from("<HHH", data, 8))
        result["i16_at_8_10_12"] = list(struct.unpack_from("<hhh", data, 8))
        result["i32_at_14_18_22"] = list(struct.unpack_from("<iii", data, 14))
        result["i32_at_26_30_34"] = list(struct.unpack_from("<iii", data, 26))
        result["i32_at_38_42_46"] = list(struct.unpack_from("<iii", data, 38))
        result["u16_at_50_52_54"] = list(struct.unpack_from("<HHH", data, 50))
        result["u32_at_56"] = struct.unpack_from("<I", data, 56)[0]
        result["i16_at_56"] = struct.unpack_from("<h", data, 56)[0]
        result["u16_at_58"] = struct.unpack_from("<H", data, 58)[0]
        poly = archive.get(("POLY", result["u32_at_56"]))
        result["poly_same_id"] = poly["filename"] if poly else None
    elif chunk["tag"] in ("INCL", "BMID", "BMPJ", "ANIM", "MGDF"):
        result["u16_values"] = list(struct.unpack_from("<" + "H" * ((len(data) - 8) // 2), data, 8))
        result["payload_hex"] = data[8:].hex()
        result["ascii_runs"] = __import__("re").findall(r"[\x20-\x7e]{3,}", data[8:].decode("latin1"))
    else:
        result["payload_hex"] = data[8:].hex()
    return result


def inspect(path, selected):
    archive = resources(path)
    lengths = collections.defaultdict(collections.Counter)
    counts = collections.Counter()
    object_poly = collections.Counter()
    object_high = collections.Counter()
    include_matches = collections.Counter()
    external_include_names = collections.Counter()
    bmpj_matches = collections.Counter()
    bmid_second = collections.Counter()
    samples = []
    for (category, _), resource in archive.items():
        if category != "BWD":
            continue
        all_chunks = list(chunks(resource))
        for chunk in all_chunks:
            tag, raw = chunk["tag"], chunk["raw"]
            lengths[tag][len(raw)] += 1
            counts[tag] += 1
            if tag == "OBJ" and len(raw) == 60:
                rid = struct.unpack_from("<I", raw, 56)[0]
                object_poly["matching_POLY_ID" if ("POLY", rid) in archive else "absent_POLY_ID"] += 1
                object_high[struct.unpack_from("<H", raw, 58)[0]] += 1
            if tag == "INCL" and len(raw) >= 10:
                rid = struct.unpack_from("<H", raw, 8)[0]
                named = raw[10:].split(b"\0")[0].decode("ascii", "replace")
                target = archive.get(("BWD", rid))
                include_matches["BWD_ID_exists" if target else "BWD_ID_absent"] += 1
                if target:
                    include_matches["ID_and_name_agree" if named.casefold() == target["name"].casefold() else "ID_name_disagree"] += 1
                else:
                    external_include_names[f"{rid:#06x}:{named}"] += 1
            if tag == "BMPJ":
                rid = struct.unpack_from("<H", raw, 8)[0]
                named = raw[10:].split(b"\0")[0].decode("ascii", "replace")
                target = archive.get(("CEL", rid))
                bmpj_matches["CEL_ID_and_name_agree" if target and named.casefold() == target["name"].casefold() else "unmatched"] += 1
            if tag == "BMID":
                bmid_second[struct.unpack_from("<H", raw, 10)[0]] += 1
        if resource["filename"].casefold() in selected:
            sample = {key: value for key, value in resource.items() if key != "payload"}
            sample["payload_sha256"] = hashlib.sha256(resource["payload"]).hexdigest()
            sample["chunks"] = [describe(chunk, archive) for chunk in all_chunks]
            samples.append(sample)
    return {"source": str(path), "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "method": "Static byte correlations only; offset labels are not semantic assertions",
            "bwd_count": sum(category == "BWD" for category, _ in archive),
            "chunk_counts": counts, "chunk_lengths": lengths,
            "OBJ_u32_at_56_POLY_correspondence": object_poly,
            "OBJ_u16_at_58_counts": object_high,
            "INCL_u16_at_8_BWD_correspondence": include_matches,
            "INCL_unresolved_ID_and_name_counts": external_include_names,
            "BMPJ_u16_at_8_and_name_at_10_CEL_correspondence": bmpj_matches,
            "BMID_u16_at_10_counts": bmid_second, "samples": samples}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("--sample", action="append", default=[])
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    result = inspect(args.project, {name.casefold() for name in args.sample})
    output = json.dumps(result, indent=2) + "\n"
    if args.output:
        args.output.write_text(output)
    else:
        print(output, end="")
