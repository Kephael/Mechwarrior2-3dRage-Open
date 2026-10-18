#!/usr/bin/env python3
"""Read-only PE32 inventory of extracted media, using only Python's stdlib.

Scans signatures rather than extensions: MECH2.EX_ is an uncompressed PE.
This is a bounded parser for the supplied media, not a general PE validator.
"""
import argparse
import hashlib
import json
import struct
from pathlib import Path


def inspect(path: Path, root: Path):
    data = path.read_bytes()
    if data[:2] != b"MZ":
        return None
    record = {"path": path.relative_to(root).as_posix(), "size": len(data),
              "sha256": hashlib.sha256(data).hexdigest()}
    if len(data) < 64:
        return record | {"format": "MZ (short header)"}
    pe = struct.unpack_from("<I", data, 60)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        return record | {"format": data[pe:pe + 2].decode("ascii", "replace") or "MZ"}
    u16 = lambda at: struct.unpack_from("<H", data, at)[0]
    u32 = lambda at: struct.unpack_from("<I", data, at)[0]
    opt = pe + 24
    record.update(format="PE32", machine=hex(u16(pe + 4)),
                  timestamp_raw=u32(pe + 8), characteristics=hex(u16(pe + 22)))
    if u16(opt) != 0x10B:
        return record | {"format": "PE (unsupported optional header)"}
    base = u32(opt + 28)
    record.update(image_base=hex(base), entry_rva=hex(u32(opt + 16)),
                  entry_va=hex(base + u32(opt + 16)), subsystem=u16(opt + 68))
    sections = []
    at = opt + u16(pe + 20)
    for index in range(u16(pe + 6)):
        section = at + 40 * index
        sections.append({"name": data[section:section + 8].split(b"\0")[0].decode("ascii", "replace"),
                         "virtual_size": u32(section + 8), "rva": u32(section + 12),
                         "raw_size": u32(section + 16), "file_offset": u32(section + 20)})
    record["sections"] = sections

    def offset(rva):
        if rva < u32(opt + 60):
            return rva
        for section in sections:
            delta = rva - section["rva"]
            if 0 <= delta < section["raw_size"]:
                result = section["file_offset"] + delta
                if result >= len(data):
                    break
                return result
        raise ValueError(f"RVA outside raw data: {rva:#x}")

    def string(rva):
        at = offset(rva)
        return data[at:data.index(b"\0", at)].decode("ascii", "replace")

    imports = []
    import_rva = u32(opt + 104)
    if import_rva:
        at = offset(import_rva)
        while any(data[at:at + 20]):
            lookup, _, _, dll_rva, iat = struct.unpack_from("<IIIII", data, at)
            symbols = []
            slot = offset(lookup or iat)
            count = 0
            while (thunk := u32(slot)):
                symbol = {"iat_rva": hex(iat + count * 4), "iat_va": hex(base + iat + count * 4)}
                if thunk & 0x80000000:
                    symbol["ordinal"] = thunk & 0xFFFF
                else:
                    symbol["name"] = string(thunk + 2)
                    symbol["hint"] = u16(offset(thunk))
                symbols.append(symbol)
                slot += 4
                count += 1
            imports.append({"dll": string(dll_rva), "symbols": symbols})
            at += 20
    record["imports"] = imports
    exports = []
    export_rva, export_size = u32(opt + 96), u32(opt + 100)
    if export_rva:
        at = offset(export_rva)
        record["export_module_name"] = string(u32(at + 12))
        ordinal_base, n_funcs, n_names, functions, names, ordinals = struct.unpack_from("<IIIIII", data, at + 16)
        named = {}
        for index in range(n_names):
            ordinal = u16(offset(ordinals) + index * 2)
            named.setdefault(ordinal, []).append(string(u32(offset(names) + index * 4)))
        for index in range(n_funcs):
            rva = u32(offset(functions) + index * 4)
            if not rva:
                continue
            symbol = {"ordinal": ordinal_base + index, "names": named.get(index, []),
                      "rva": hex(rva), "va": hex(base + rva)}
            if export_rva <= rva < export_rva + export_size:
                symbol["forwarder"] = string(rva)
            exports.append(symbol)
    record["exports"] = exports
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    records = []
    for path in sorted(args.root.rglob("*")):
        if not path.is_file():
            continue
        with path.open("rb") as file:
            if file.read(2) != b"MZ":
                continue
        try:
            record = inspect(path, args.root)
        except (ValueError, struct.error, IndexError) as error:
            record = {"path": path.relative_to(args.root).as_posix(), "error": str(error)}
        records.append(record)
    args.output.write_text(json.dumps({"source_root": str(args.root), "method": "static PE headers, imports, exports; no execution", "binaries": records}, indent=2) + "\n")
    print(f"Inventoried {len(records)} MZ binaries to {args.output}")


if __name__ == "__main__":
    main()
