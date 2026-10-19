# Selected chassis and MGDF binding

Inspected 2026-10-18. Sources are the ATI `MW2.DLL` and `MW2.PRJ`, with
identities recorded in `evidence/chassis-bindings.json`. This is static evidence
and reconstruction validation; the original game was not executed.

## Resource loading evidence

Retained Ghidra evidence in `evidence/rea-gameplay-session.json` establishes:

| Routine | Observation | Evidence ID |
| --- | --- | --- |
| `FUN_1003bb70`, `0x1003bb70` | MGDF chunk payload is passed to the seven-output loader for the active mover. | `ev_14bf0a29badaab74a004b6235c825c0809c3d859ddc40d2c1f46c61cd3508680` |
| `FUN_1003de10`, `0x1003de10` | Loads MGEO through the generic resource helper with name-table selector 5; outputs clearance, four unresolved words, twist limit and collision radius. | `ev_b21ec3951c8d293cf55436db7ad6d8a2ff67e3a7b3f4876508b5030613336d7c` |
| `FUN_10025ce0`, `0x10025ce0` | A numeric selector loads by ID; selector -1 first resolves its name using the supplied lookup-table ID. It can also fall back to loose files, outside the archive-only reconstruction. | `ev_5f3428b87cf49cfd3ae1e84e0bb854bb7ab101a32e91c27013b9e41eafb9b029` |
| `FUN_10025c20`, `0x10025c20` | Decodes ten-byte table names using byte negation, compares names case-insensitively and returns the associated 16-bit ID. | `ev_75ccf2847940f8744d71995fef9adf96bdf19ca0fd0b9023679c0257b5831891` |

Archive `TABL:5` is `MGDTABLE.TBL`. Actual MGDF payloads contain a signed
16-bit selector followed by the symbolic name; the ordinary chassis payloads
have only ten bytes after that selector. The native generic helper copies
twelve bytes. The reconstruction bounds the name read to its chunk instead
of reproducing that overread. Numeric selectors remain authoritative even
when a supplied name disagrees. Named references use TABL:5, rather than guessing
an MGEO filename. Missing or conflicting references are explicit errors.

## Chassis selection policy and runtime integration

The archive's `MECH.MTB` records associate three-letter loadout codes with
internal model stems. `load_mech_chassis` uses that association as the modern
CLI's selection policy: for example `KTF00STD.MEK` maps through record `ktf` /
`kitfox`, loads `KITFOX.BWD`, then follows its MGDF to `KITFOX.MGI`. The BWD
walker follows includes; this helper rejects conflicting MGDF resources across
the traversal. This policy is supported by corpus associations; it is not a
claim that every original shell/custom-loadout selection path is reconstructed.

Both `mech2 sim` and `mech2 play` now initialize from the same binding. The
viewer uses the bound BWD for the player model, replacing its hardcoded prefix
map and silent Timber Wolf fallback. Model origin starts at decoded clearance.
Zero twist limits remain zero. The four unresolved MGDF words are preserved
without using them as movement rates.

Corpus examples:

| Loadout | Model / parameters | Clearance | Radius | Twist limit |
| --- | --- | ---: | ---: | ---: |
| `TBR00STD.MEK` | `TIMBRWLF.BWD` / `TIMBRWLF.MGI` | 550 | 545 | 90 degrees |
| `KTF00STD.MEK` | `KITFOX.BWD` / `KITFOX.MGI` | 480 | 450 | 15 degrees |

The earlier documentation's 750-unit Timber Wolf clearance was incorrect: 750
appeared in synthetic decoder tests and had been mistaken for a corpus value.
Those synthetic tests still intentionally use 750; the corpus test now checks
the actual 550-unit value. The former viewer also missed real prefixes such as
`FRM`, `KTF`, `HLB`, `GRG`, `MRD` and `STM`, selecting Timber Wolf for them.

All 76 MEK loadouts represented by the 17-entry chassis table resolve. The
remaining 21 archive MEKs with unlisted prefixes fail
explicitly; their selection needs additional mapping evidence. Missing tables,
models, MGEO IDs and ambiguous chassis prefixes also fail. Loose-file MGDF
loading and general multiple-mover BWD dispatch remain outside this helper.

## Validation

`chassis_test` uses synthetic archives to verify numeric authority, named-table
aliases, includes, malformed and missing selectors, conflicting references,
unknown loadouts, origin clearance and zero twist limits. Its checks remain
active in Release. `original_chassis` checks all 97 archive MEKs, with 76 bound
and 21 explicitly unsupported, including distinct Timber Wolf / Kit Fox values.

Real-asset headless simulation runs for both loadouts complete. A Kit Fox
`mech2 play` smoke run with dummy SDL drivers writes ignored
`scratch/chassis-kitfox.bmp`; this validates the reconstruction frontend, not
the original renderer. Whole-project and sanitizer results are recorded in
`evidence/validation-status.json`.
