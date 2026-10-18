#!/usr/bin/env python3
"""Compare the C++ RNG with the original, isolated i386 arithmetic machine code.

Requires GNU as/ld and a Linux kernel permitting i386 ELF execution. No Windows
entry point, DLL initializer, imported function or other original code is run.
The exact original 40-byte seed/RNG region is checked before execution.
"""
import argparse
import hashlib
import json
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

SOURCE_SHA256 = "c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739"
SEED_VA = 0x1006784D
RNG_VA = 0x10067857
STATE_VA = 0x1019A068
EXPECTED = bytes.fromhex(
    "8b442404a368a01910c3"
    "a168a0191069c0fd43030005c39e2600a368a01910250000ff7fc1e810c3"
)
SEEDS = [0, 1, 0xFFFFFFFF, 0x12345678]


def original_bytes(path):
    data = path.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if digest != SOURCE_SHA256:
        raise ValueError("MW2.DLL identity differs from the reviewed ATI-edition binary")
    pe = struct.unpack_from("<I", data, 60)[0]
    optional = pe + 24
    base = struct.unpack_from("<I", data, optional + 28)[0]
    section_table = optional + struct.unpack_from("<H", data, pe + 20)[0]
    for index in range(struct.unpack_from("<H", data, pe + 6)[0]):
        section = section_table + index * 40
        _, rva, raw_size, raw_offset = struct.unpack_from("<IIII", data, section + 8)
        delta = SEED_VA - base - rva
        if 0 <= delta and delta + len(EXPECTED) <= raw_size:
            code = data[raw_offset + delta:raw_offset + delta + len(EXPECTED)]
            if code != EXPECTED:
                raise ValueError("Original seed/RNG bytes do not match the reviewed instructions")
            return code, raw_offset + delta
    raise ValueError("Seed/RNG code range is not file-backed")


def run_oracle(code, count, manifest):
    for tool in ("as", "ld"):
        if shutil.which(tool) is None:
            raise RuntimeError(f"GNU {tool} is unavailable; no installation attempted")
    assembly = f"""
.section .text
.global _start
_start:
    movl $seeds, %edi
    movl $outputs, %ebp
    movl $4, %esi
seed_loop:
    pushl (%edi)
    call original_seed
    addl $4, %esp
    movl ${count}, %ecx
value_loop:
    call original_rng
    movl %eax, (%ebp)
    addl $4, %ebp
    decl %ecx
    jnz value_loop
    addl $4, %edi
    decl %esi
    jnz seed_loop
    movl $outputs, %ecx
    movl ${4 * len(SEEDS) * count}, %edx
write_loop:
    movl $4, %eax
    movl $1, %ebx
    int $0x80
    testl %eax, %eax
    jle failed
    addl %eax, %ecx
    subl %eax, %edx
    jnz write_loop
    movl $1, %eax
    xorl %ebx, %ebx
    int $0x80
failed:
    movl $1, %eax
    movl $1, %ebx
    int $0x80
.section .data
seeds: .long {','.join(str(seed) for seed in SEEDS)}
.section .bss
.balign 4
outputs: .skip {4 * len(SEEDS) * count}
.section .original,"ax"
original_seed:
    .byte {','.join(hex(byte) for byte in code[:10])}
original_rng:
    .byte {','.join(hex(byte) for byte in code[10:])}
.section .state,"aw",@nobits
    .skip 4
.section .note.GNU-stack,"",@progbits
"""
    linker = f"""
ENTRY(_start)
PHDRS {{ harness PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6);
        original PT_LOAD FLAGS(5); state PT_LOAD FLAGS(6); }}
SECTIONS {{
    . = 0x08048000;
    .text : {{ *(.text) }} :harness
    . = ALIGN(0x1000);
    .data : {{ *(.data) }} :data
    .bss : {{ *(.bss) }} :data
    . = {SEED_VA};
    .original : {{ *(.original) }} :original
    . = {STATE_VA};
    .state : {{ *(.state) }} :state
    /DISCARD/ : {{ *(.note.GNU-stack) }}
}}
"""
    with tempfile.TemporaryDirectory(prefix="mech2-rng-oracle-") as directory:
        temp = Path(directory)
        (temp / "oracle.s").write_text(assembly)
        (temp / "oracle.ld").write_text(linker)
        subprocess.run(["as", "--32", "-o", str(temp / "oracle.o"), str(temp / "oracle.s")], check=True, capture_output=True)
        subprocess.run(["ld", "-m", "elf_i386", "-T", str(temp / "oracle.ld"), "-o", str(temp / "oracle"), str(temp / "oracle.o")], check=True, capture_output=True)
        harness_hash = hashlib.sha256((temp / "oracle").read_bytes()).hexdigest()
        manifest["harness_sha256"] = harness_hash
        manifest["build_status"] = "assembled and linked successfully"
        result = subprocess.run([str(temp / "oracle")], check=True, capture_output=True, timeout=10)
    if len(result.stdout) != count * len(SEEDS) * 4:
        raise RuntimeError("Isolated oracle produced an unexpected output length")
    values = struct.unpack(f"<{count * len(SEEDS)}I", result.stdout)
    return [list(values[index * count:(index + 1) * count]) for index in range(len(SEEDS))], harness_hash


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=Path("extracted/MW2.DLL"))
    parser.add_argument("--port", type=Path, help="Built mech2 executable; expects rng SEED COUNT with decimal values on stdout")
    parser.add_argument("--count", type=int, default=256)
    parser.add_argument("--output", type=Path, default=Path("evidence/rng-oracle.json"))
    args = parser.parse_args()
    if not 1 <= args.count <= 4096:
        parser.error("--count must be between 1 and 4096")
    manifest = {"source": str(args.binary), "source_sha256": SOURCE_SHA256,
                "seed_va": hex(SEED_VA), "rng_va": hex(RNG_VA), "state_va": hex(STATE_VA),
                "scope": "Only reviewed original 40-byte seed/RNG region executed inside a Linux i386 syscall harness; no DLL entry/imports",
                "method": "Original bytes copied unchanged at original VA; writable four-byte global at original VA; compare returned eax sequence",
                "count_per_seed": args.count}
    status = 0
    try:
        code, offset = original_bytes(args.binary)
        manifest.update(code_file_offset=hex(offset), code_hex=code.hex(), code_sha256=hashlib.sha256(code).hexdigest())
        sequences, harness_hash = run_oracle(code, args.count, manifest)
        manifest.update(harness_sha256=harness_hash, oracle_status="executed", results=[])
        for seed, sequence in zip(SEEDS, sequences):
            entry = {"seed": seed, "first_values": sequence[:16],
                     "sequence_u32le_sha256": hashlib.sha256(struct.pack(f"<{len(sequence)}I", *sequence)).hexdigest()}
            if args.port:
                result = subprocess.run([str(args.port.resolve()), "rng", str(seed), str(args.count)], check=True, text=True, capture_output=True, timeout=10)
                actual = [int(value) for value in result.stdout.split()]
                entry["port_match"] = actual == sequence
                if actual != sequence:
                    status = 1
                    entry["port_length"] = len(actual)
                    entry["first_difference"] = next((index for index, (a, b) in enumerate(zip(sequence, actual)) if a != b), min(len(sequence), len(actual)))
            manifest["results"].append(entry)
        if args.port:
            manifest.update(port=str(args.port), port_sha256=hashlib.sha256(args.port.read_bytes()).hexdigest(), comparison="passed" if status == 0 else "failed")
        else:
            manifest["comparison"] = "not requested; invoke --port PATH for differential validation"
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        if manifest.get("oracle_status") == "executed":
            manifest["comparison"] = "blocked"
        else:
            manifest["oracle_status"] = "blocked"
        manifest["blocker"] = f"{type(error).__name__}: {error}"
        if isinstance(error, subprocess.CalledProcessError):
            manifest["process_returncode"] = error.returncode
            if error.returncode == -31:
                manifest["limitation"] = "Isolated i386 process received SIGSYS; host policy may reject its Linux i386 syscalls. Original RNG output was not obtained. No differential validation was completed."
        status = 1
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"RNG oracle: {manifest.get('oracle_status')}; comparison: {manifest.get('comparison', 'unavailable')}; evidence: {args.output}")
    return status


if __name__ == "__main__":
    raise SystemExit(main())
