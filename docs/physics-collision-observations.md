# Collision fidelity review

Target: ATI `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.
REA/Ghidra 12.1.2 pseudocode query `0x1000c5d0`, evidence
`ev_ec850ce74fe5b1776c0d14635e6e1972b008b0eaf592d93ebf27f6d417352843`.
Raw export is ignored: `scratch/rea-physics-session.json`.

`FUN_1000c5d0` scans active type-6 objects. Its ordinary branch tests the
three-dimensional distance from candidate position to obstacle `+0x34/+0x38/+0x3c`
against obstacle `+0x40` plus mover `+0xe8` (the decoded MGDF collision radius).
It pushes the candidate onto the summed-radius sphere. Near-zero separation
uses a positive-Z normal; otherwise the normal is the normalized separation.

The resulting mover velocity is normal times one eighth of the length of the
proposed velocity at mover `+0x100/+0x104/+0x108`. Its sign is positive when
one quarter of that speed is at most 8 native units/tick, negative above 8.
This is not a general reflection of the incoming normal component. A separate
`0x50` object-flag branch transfers an impulse and returns without this push-out;
its damage/object semantics remain to be followed. These are static decompiler
observations, not runtime collision comparisons.

The current `BuildingCollider` uses expanded XZ AABBs and a half-speed normal
reflection. Earlier comments attributed that proxy directly to an interior
`0x1000c5db` address; this review corrects that claim. Its footprints and damping
are still approximations. `Simulation` now retains the collider's returned
velocity vector, rather than discarding it and halving the scalar speed.

Next: recover `FUN_1000bd50` collision dispatch and the type-6 sphere-center/radius
registration, separate native obstacle kinds from the current proxy collection,
then implement the native branches and mover contacts. Do not replace all
building AABBs with spheres solely on the evidence for this one branch.
