#!/usr/bin/env python3
"""Function map of the original binaries against the port.

For each of MW2.DLL, MW2SHELL.DLL and MECH2.EX_ it takes the analyzed procedures (a TSV of
address, name, external, thunk from REA's list_procedures) and an `objdump -d -M intel`
disassembly, builds the direct call graph and the function-pointer references (code
immediates and data words), and classifies every game function (the runtime library and
import thunks are left out) by what the repository cites:

  ported      cited in src/ or include/ (the code names the routine it reconstructs)
  traced      cited only in docs/, tests/ or evidence/ ledgers
  absorbed    not cited, but every caller is ported or traced (a helper folded into them)
  multiplayer not cited and only reachable from DirectPlay / NetMech code
  missing     not cited, with at least one caller (or pointer) that is not covered
  unreached   not cited and nothing calls or points to it

Usage:
  function_audit.py --binary MW2.DLL extracted/MW2.DLL procs.tsv mw2dll.asm 0x10065066 \
                    --binary MW2SHELL.DLL ... --binary MECH2.EX_ ... \
                    --json evidence/function-map.json --markdown docs/function-map.md

Disassembly and procedure lists are inputs only; they are not committed.
"""
from __future__ import annotations

import argparse
import bisect
import json
import re
import struct
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CODE_DIRS = ("src", "include")
TRACE_DIRS = ("docs", "tests", "evidence", "tools")
# Inventories list every function; they are not evidence that one was examined.
SKIP_FILES = {"evidence/pe-inventory.json", "docs/function-map.md", "evidence/function-map.json",
              "evidence/function-dispositions.json",
              "docs/binary-inventory.md"}
SHELL_HINT = re.compile(r"shell|smacker|mpack|hypertext", re.I)
NOT_PORTED = re.compile(r"not ported|unported|not implemented|not reconstructed|isn't ported", re.I)
NETWORK_IMPORT = re.compile(r"DPLAY|WSOCK|NETMECH", re.I)
ADDRESS = re.compile(r"\b(?:FUN_|DAT_|PTR_DAT_|0x)(10[0-9a-fA-F]{6}|00?4[01][0-9a-fA-F]{4})\b")


def load_procs(path: Path, code_end: int):
    functions, imports = {}, {}
    for line in path.read_text().splitlines():
        address, name, external, thunk = line.split("\t")
        if not address.startswith("0x"):
            continue
        a = int(address, 16)
        if "::" in name:
            imports[a] = name
        elif external == "false":
            functions[a] = name
    game = {a: n for a, n in functions.items() if a < code_end}
    return game, functions, imports


def pe_sections(data: bytes):
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    count = struct.unpack_from("<H", data, pe + 6)[0]
    optional = struct.unpack_from("<H", data, pe + 20)[0]
    base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
    out = []
    for i in range(count):
        o = pe + 24 + optional + i * 40
        name = data[o:o + 8].rstrip(b"\0").decode(errors="replace")
        vsize, va, rsize, raw = struct.unpack_from("<IIII", data, o + 8)
        out.append((name, base + va, vsize, raw, rsize))
    return out


def graph(asm: Path, starts: list[int], targets: set[int], imports: dict[int, str], image: bytes):
    """Direct calls/jumps between functions, pointer immediates, and data-table pointers."""
    calls = defaultdict(set)      # caller -> callees
    pointers = defaultdict(set)   # function -> functions whose address it loads
    import_calls = defaultdict(set)
    line_re = re.compile(r"^\s*([0-9a-f]+):\s+(?:[0-9a-f]{2} )+\s*(\S+)\s*(.*)$")
    for line in asm.read_text(errors="replace").splitlines():
        m = line_re.match(line)
        if not m:
            continue
        at = int(m.group(1), 16)
        i = bisect.bisect_right(starts, at) - 1
        if i < 0:
            continue
        owner = starts[i]
        op, rest = m.group(2), m.group(3)
        for value in re.findall(r"0x([0-9a-f]+)", rest):
            v = int(value, 16)
            if v in targets and v != owner:
                if op.startswith("call") or op.startswith("j"):
                    calls[owner].add(v)
                else:
                    pointers[owner].add(v)
            if v in imports and (op.startswith("call") or op.startswith("j")):
                import_calls[owner].add(imports[v])
        ds = re.search(r"ds:0x([0-9a-f]+)", rest)
        if ds and op.startswith("call"):
            import_calls[owner].add("ds:" + ds.group(1))
    # Data words equal to a function start: vtables, callback and dispatch tables.
    # A start whose preceding instruction falls through (no ret / jmp / padding) continues
    # the previous function: Ghidra split a tail off it.
    fragments = {}
    previous_op, previous_owner = None, None
    start_set = set(starts)
    for line in asm.read_text(errors="replace").splitlines():
        m = line_re.match(line)
        if not m:
            continue
        at = int(m.group(1), 16)
        if at in start_set and previous_op is not None and previous_owner is not None:
            if not (previous_op.startswith("ret") or previous_op.startswith("jmp") or previous_op in ("int3", "lea", "xchg", "mov")):
                fragments[at] = previous_owner
        if m.group(2) != "nop":  # Padding is judged by what precedes it.
            previous_op = m.group(2)
        i = bisect.bisect_right(starts, at) - 1
        previous_owner = starts[i] if i >= 0 else None
    data_pointed = defaultdict(list)  # function -> data locations holding its address
    for name, va, vsize, raw, rsize in pe_sections(image):
        if name.startswith(".text"):
            continue
        chunk = image[raw:raw + rsize]
        for o in range(0, len(chunk) - 3, 4):
            v = struct.unpack_from("<I", chunk, o)[0]
            if v in targets:
                data_pointed[v].append(va + o)
    return calls, pointers, import_calls, data_pointed, fragments


def iat_names(image: bytes) -> dict[int, str]:
    """Import address table slots (ds:ADDR operands of indirect calls) to DLL names."""
    pe = struct.unpack_from("<I", image, 0x3C)[0]
    base = struct.unpack_from("<I", image, pe + 24 + 28)[0]
    import_rva = struct.unpack_from("<I", image, pe + 24 + 104)[0]
    sections = pe_sections(image)

    def off(rva):
        for _, va, vsize, raw, rsize in sections:
            if va - base <= rva < va - base + max(vsize, rsize):
                return raw + rva - (va - base)
        return None

    out = {}
    o = off(import_rva)
    while o is not None:
        ilt, _, _, name_rva, iat = struct.unpack_from("<IIIII", image, o)
        if name_rva == 0:
            break
        dll = image[off(name_rva):].split(b"\0")[0].decode()
        thunk = off(ilt or iat)
        k = 0
        while thunk is not None:
            entry = struct.unpack_from("<I", image, thunk + 4 * k)[0]
            if entry == 0:
                break
            if entry & 0x80000000:
                fn = f"Ordinal_{entry & 0xffff}"
            else:
                fn = image[off(entry & 0x7fffffff) + 2:].split(b"\0")[0].decode()
            out[base + iat + 4 * k] = f"{dll}::{fn}"
            k += 1
        o += 20
    return out


def citations(binaries):
    """address -> {binary: {'code': [file:line], 'trace': [file:line]}}, and every cited
    non-function address per binary (data tables), by file attribution."""
    entries = {b["name"]: set(b["game"]) for b in binaries}
    found = defaultdict(lambda: defaultdict(lambda: {"code": [], "trace": [], "unported": []}))
    data_cited = defaultdict(set)
    named = {}
    for b in binaries:
        for a, n in b["game"].items():
            if not n.startswith(("FUN_", "thunk_", "FID_")) and re.fullmatch(r"[A-Za-z_]\w{3,}", n):
                named[n] = (b["name"], a)
    name_re = re.compile(r"\b(" + "|".join(map(re.escape, named)) + r")\b") if named else None
    for top in CODE_DIRS + TRACE_DIRS:
        for path in (ROOT / top).rglob("*"):
            if not path.is_file() or path.suffix in {".bin", ".png", ".ppm", ".bmp"}:
                continue
            rel = path.relative_to(ROOT).as_posix()
            if rel in SKIP_FILES:
                continue
            kind = "code" if top in CODE_DIRS else "trace"
            shellish = bool(SHELL_HINT.search(rel))
            try:
                text = path.read_text(errors="replace")
            except OSError:
                continue
            for n, line in enumerate(text.splitlines(), 1):
                if name_re:
                    for m in name_re.finditer(line):
                        binary, a = named[m.group(1)]
                        bucket = found[a][binary][kind]
                        if len(bucket) < 4 and f"{rel}:{n}" not in bucket:
                            bucket.append(f"{rel}:{n}")
                for m in ADDRESS.finditer(line):
                    a = int(m.group(1), 16)
                    owners = [name for name, e in entries.items() if a in e]
                    if not owners:
                        if a < 0x1000000:
                            data_cited["MECH2.EX_"].add(a)
                        elif shellish or SHELL_HINT.search(line):
                            data_cited["MW2SHELL.DLL"].add(a)
                        else:
                            data_cited["MW2.DLL"].add(a)
                        continue
                    if len(owners) > 1:
                        context = line if SHELL_HINT.search(line) else ""
                        prefer = "MW2SHELL.DLL" if (shellish or context) else "MW2.DLL"
                        owners = [prefer] if prefer in owners else owners[:1]
                    ref = f"{rel}:{n}"
                    bucket = found[a][owners[0]]["unported" if NOT_PORTED.search(line) else kind]
                    if len(bucket) < 4 and ref not in bucket:
                        bucket.append(ref)
    return found, data_cited


def classify(binary, cited):
    game = binary["game"]
    calls, pointers, import_calls, data_pointed, fragments = binary["graph"]
    dispositions = binary.get("dispositions", [])
    callers = defaultdict(set)
    for caller, callees in calls.items():
        for c in callees:
            callers[c].add(caller)
    for owner, targets in pointers.items():
        for t in targets:
            callers[t].add(owner)
    status = {}
    for d in dispositions:  # Known gaps override what the citations suggest.
        if d.get("force"):
            for a in game:
                if d["from"] <= a <= d["to"] and a not in status:
                    status[a] = d["status"]
    for a in game:
        if a in status:
            continue
        c = cited.get(a, {}).get(binary["name"])
        if c and c["unported"] and not c["code"]:
            status[a] = "gap"
        elif c and c["code"]:
            status[a] = "ported"
        elif c and c["trace"]:
            status[a] = "traced"
    def disposition(a):
        for d in dispositions:
            if d["from"] <= a <= d["to"]:
                return d
        return None
    for a in game:
        if a in status:
            continue
        d = disposition(a)
        if d:
            status[a] = d["status"]
    # Handlers reached only through a data table the port cites (its base up to 0x600
    # bytes before the pointer) are implemented with that table.
    tables = sorted(binary.get("data_cited", ()))
    table_of = {}
    for a in game:
        if a in status:
            continue
        for location in data_pointed.get(a, ()):
            i = bisect.bisect_right(tables, location) - 1
            if i >= 0 and location - tables[i] < 0x600:
                status[a] = "absorbed"
                table_of[a] = tables[i]
                break
    # Network seeds: functions calling DirectPlay / NetMech imports.
    iat = binary["iat"]
    network = set()
    for a in game:
        names = {iat.get(int(x[3:], 16), x) if x.startswith("ds:") else x for x in import_calls.get(a, ())}
        if any(NETWORK_IMPORT.search(n) for n in names):
            network.add(a)
    for a in binary.get("network_seeds", ()):
        if a in game:
            network.add(a)
    # A function is network-only when every caller is network-only (fixpoint).
    changed = True
    while changed:
        changed = False
        for a in game:
            if a in network or a in data_pointed:
                continue
            cs = callers.get(a, set()) & set(game)
            if cs and cs <= network:
                network.add(a)
                changed = True
    # Uncited helpers take their callers' coverage once every caller is classified: absorbed
    # when any caller is covered (ported, traced or absorbed), otherwise the callers' status
    # (a gap's helper is part of the gap; a platform, library or debug helper likewise).
    covered = ("ported", "traced", "absorbed")
    inherited = ("gap", "platform", "library", "debug", "dead", "multiplayer")
    changed = True
    while changed:
        changed = False
        for a in game:
            if a in status:
                continue
            cs = callers.get(a, set()) & set(game)
            kinds = [status.get(c, "").split(":")[-1] for c in cs]
            if not cs or not all(k in covered + inherited for k in kinds):
                continue
            if any(k in covered for k in kinds):
                status[a] = "absorbed"
            else:
                status[a] = next(k for k in inherited if k in kinds)
            changed = True
    # Fragments take their parent's status (following chains of split tails).
    for a in sorted(game):
        if a in fragments and (a not in status or status[a] in ("absorbed",)):
            parent = fragments[a]
            while parent in fragments and parent not in status:
                parent = fragments[parent]
            if parent in status:
                status[a] = "fragment:" + status[parent].split(":")[-1]
    for a in game:
        if a in status:
            continue
        cs = callers.get(a, set()) & set(game)
        if a in network:
            status[a] = "multiplayer"
        elif not cs and a not in data_pointed:
            status[a] = "unreached"
        else:
            status[a] = "missing"
    binary["table_of"] = table_of
    binary["network"] = network
    return status, callers


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", nargs=5, action="append", required=True,
                    metavar=("NAME", "IMAGE", "PROCS", "ASM", "CODE_END"))
    ap.add_argument("--network-seeds", action="append", default=[], metavar="NAME:ADDR,ADDR")
    ap.add_argument("--dispositions", help="JSON: {binary: [{from, to, status, note}]}")
    ap.add_argument("--json", required=True)
    ap.add_argument("--markdown", required=True)
    args = ap.parse_args()
    seeds = defaultdict(set)
    for spec in args.network_seeds:
        name, _, rest = spec.partition(":")
        seeds[name] |= {int(x, 16) for x in rest.split(",") if x}
    binaries = []
    for name, image_path, procs, asm, end in args.binary:
        image = Path(image_path).read_bytes()
        game, functions, imports = load_procs(Path(procs), int(end, 16))
        starts = sorted(functions)
        b = {"name": name, "game": game, "iat": iat_names(image), "network_seeds": seeds.get(name, set())}
        if args.dispositions:
            spec = json.loads(Path(args.dispositions).read_text()).get(name, [])
            b["dispositions"] = [{"from": int(d["from"], 16), "to": int(d.get("to", d["from"]), 16),
                                  "status": d["status"], "note": d.get("note", ""), "force": d.get("force", False)} for d in spec]
            # The narrowest disposition covering an address decides it (and gives its note).
            b["dispositions"].sort(key=lambda d: d["to"] - d["from"])
        b["graph"] = graph(Path(asm), starts, set(functions), imports, image)
        b["size"] = {a: (starts[i + 1] - a if i + 1 < len(starts) else 0) for i, a in enumerate(starts)}
        binaries.append(b)
    cited, data_cited = citations(binaries)
    for b in binaries:
        b["data_cited"] = data_cited.get(b["name"], set())
    report = {"binaries": []}
    md = ["# Function map", "",
          "Every game function of the shipped binaries against the port, generated by",
          "`tools/function_audit.py` (see its header for the inputs). The runtime library and",
          "import thunks are excluded. Status:", "",
          "- **ported**: cited in `src/` or `include/`.",
          "- **traced**: cited only in `docs/`, `tests/` or the evidence ledgers.",
          "- **absorbed**: not cited, but every caller is covered (a helper folded into its callers).",
          "- **multiplayer**: not cited and only reachable from DirectPlay / NetMech code.",
          "- **missing**: not cited, with a caller or pointer that is not covered.",
          "- **unreached**: not cited, and nothing calls or points to it (dead code or only reached",
          "  through computed calls).",
          "- **platform** / **library** / **dead**: dispositions from `evidence/function-dispositions.json`:",
          "  the Windows layer the port replaces (window procedures, DisplayDib / GDI / DirectDraw",
          "  drivers, the message pump), statically linked libraries (Miles VFX), and code nothing reaches.",
          "- **debug**: developer-only code (debug overlays and dumps) the port does not carry.",
          "- **gap**: a confirmed shortfall recorded in the dispositions (the port lacks what it does).",
          "- **fragment:X**: a tail Ghidra split off the function before it (the previous instruction",
          "  falls through), with that function's status.", "",
          "Citations are matched by address; MW2.DLL and MW2SHELL.DLL share the 0x1000xxxx range,",
          "so an address that is a function in both is attributed by the citing file (shell files",
          "to MW2SHELL.DLL, the rest to MW2.DLL). Sizes are the distance to the next function.", ""]
    gaps_md = ["## Gaps", "", "Every function the port lacks (gap), could not be matched (missing) or leaves out",
               "as developer-only (debug), outside multiplayer:", ""]
    for b in binaries:
        status, callers = classify(b, cited)
        counts = defaultdict(int)
        sizes = defaultdict(int)
        for a, s in status.items():
            counts[s] += 1
            sizes[s] += b["size"].get(a, 0)
        rows = []
        for a in sorted(b["game"]):
            c = cited.get(a, {}).get(b["name"], {"code": [], "trace": [], "unported": []})
            rows.append({
                "address": f"0x{a:08x}", "name": b["game"][a], "size": b["size"].get(a, 0),
                "status": status[a], "code": c["code"], "trace": c["trace"], "unported": c["unported"],
                "callers": [f"0x{x:08x}" for x in sorted(callers.get(a, set()) & set(b["game"]))][:6],
                "network": a in b.get("network", set()),
                "note": next((d["note"] for d in b.get("dispositions", []) if d["from"] <= a <= d["to"]), "")
                        or (f"through the table at 0x{b['table_of'][a]:08x}" if a in b.get("table_of", {}) else ""),
            })
        report["binaries"].append({"name": b["name"], "counts": dict(counts), "bytes": dict(sizes), "functions": rows})
        for r in rows:
            if r["status"] == "gap" or (r["status"] in ("missing", "debug") and not r["network"]):
                why = r["note"] or ", ".join(r["unported"][:1]) or ("callers " + ", ".join(r["callers"][:3]))
                gaps_md.append(f"- {b['name']} {r['address']} ({r['size']} bytes, {r['status']}): {why}")
        md += [f"## {b['name']}", "", "| Status | Functions | Bytes |", "| --- | ---: | ---: |"]
        order = ["ported", "traced", "absorbed", "platform", "library", "dead", "debug", "multiplayer", "gap", "missing", "unreached"]
        for s in order + sorted(k for k in counts if k not in order):
            md.append(f"| {s} | {counts.get(s, 0)} | {sizes.get(s, 0)} |")
        net = [r for r in rows if r["network"]]
        md += ["", f"{len(net)} functions are network code (DirectPlay / NetMech, or reached only from it), "
               "marked *net* below; multiplayer is milestone 10.",
               "", "| Address | Size | Status | Cited in / callers |", "| --- | ---: | --- | --- |"]
        for r in rows:
            where = ", ".join(r["code"][:2] or r["unported"][:2] or r["trace"][:2]) or r["note"]
            if not where:
                where = "callers " + ", ".join(r["callers"][:4]) if r["callers"] else ""
            md.append(f"| {r['address']} | {r['size']} | {r['status']}{' *net*' if r['network'] else ''} | {where} |")
        md.append("")
    md[md.index("## " + binaries[0]["name"]):md.index("## " + binaries[0]["name"])] = gaps_md + [""]
    Path(args.json).write_text(json.dumps(report, indent=1) + "\n")
    Path(args.markdown).write_text("\n".join(md) + "\n")
    for b in report["binaries"]:
        print(b["name"], b["counts"], file=sys.stderr)


if __name__ == "__main__":
    main()
