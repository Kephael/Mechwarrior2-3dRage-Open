# Recovered mode-0 affine transform

Artifact: `extracted/MW2.DLL`, SHA-256
`c0509cefd31887301bd86ef8cca748211af224d9cce1a40cf87d2da6e942a739`.

Scope: the matrix constructor at MW2.DLL VA `0x1002e150`, called with EDX=0
by `0x1002e460`; helper `0x1002dd70`; point transform `0x1002dca0`; matrix
product `0x1002deb0`; affine composition `0x1002e060`. This is a static
translation of those functions, not a claim that the original game ran.
REA evidence for the constructor and wrapper is retained in
`evidence/rea-session.json` as
`ev_9fa9098ecbdb07ca41a200949f3a3a74c24e98f2261494e4aaab9cd6d3245b57` and
`ev_f3c442e24d7b85e22ffbfb01640427c62b673d7e393672c80f8d66d980a58da8`.
Direct read-only `objdump -d -Mintel` corroborates the x87 operations that the
decompiler leaves partly as assembly.

## Constants and matrix layout

The nine rotation elements are floats in row-major order at offsets 0 through
32; translation floats occupy offsets 36, 40, 44. Point transformation is
`rotation * point + translation`, treating the point as a column vector.
Memory-layout meaning is established by `0x1002dca0`, not inferred from visual
appearance. Three constructor angles are degrees. The double conversion
constant at VA `0x1017b7c8`, file offset `0x6f3c8`, bytes
`39 9d 52 a2 46 df 91 3f`, is `0.017453292519943295`.
The input-degree zero threshold is float `1.0000000116860974e-7` at VA
`0x1017b7d0`, file offset `0x6f3d0`, bytes `95 bf d6 33`.
The fixed-angle-to-degree multiplier at VA `0x1017c500`, file offset `0x70100`,
is exactly `1/65536`, bytes `00 00 80 37`.

## Mode-0 construction

Write `sx = sin(x)`, `cx = cos(x)` and similarly for y and z, after converting
degrees to radians. The mathematical matrix is `Ry(y) * Rx(x) * Rz(z)`:

```
[ cy*cz + sy*sx*sz,  sy*sx*cz - cy*sz,  sy*cx ]
[ cx*sz,             cx*cz,             -sx   ]
[ cy*sx*sz - sy*cz,  sy*sz + cy*sx*cz,  cy*cx ]
```

The actual constructor first calculates columns 0 and 2 and stores them as
floats. It calls `0x1002dd70` with EDX=1 to construct column 1 as
`column2 cross column0`, using the rounded stored floats. The port preserves
that sequence rather than independently evaluating the expanded middle column.

When both x and y are strictly below the threshold in absolute value, the
function initializes identity, then applies only z unless z is also below the
threshold. Similarly, x/z near zero selects pure y, and y/z near zero selects
pure x. General-angle execution retains tiny components; it does not clamp
each angle independently. Equality with the threshold takes the nonzero branch.
Translation is assigned after all branches.

Affine composition computes `parent.rotation * local.rotation`, and transforms
the local translation by the parent. `compose(parent, local).apply(point)` is
therefore equivalent, within floating-point rounding, to
`parent.apply(local.apply(point))`.

## Confidence and limits

Matrix signs, order, memory layout, branch comparisons, constants and column
completion have high confidence from instruction-level evidence. Tests check
positive 90-degree basis rotations, translation, threshold boundaries, tiny
angles in the general branch, determinant and orthogonality, independent
sequential coordinate rotations, and affine composition.

The port uses the host C++ sine/cosine implementation and double intermediates;
the original uses x87 FSIN/FCOS and extended intermediates with float/double
stores. Bit-for-bit transcendental equivalence is not claimed. Nonfinite
constructor arguments throw as a modern API choice; the original did not
provide this check. Other constructor mode bits, inverse transforms, runtime
animation and physical coordinate units remain outside this translation.
