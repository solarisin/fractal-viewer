# Deep zoom

How the viewer reaches a view height of 1e-290, and what goes wrong. The code is in
`src/perturb/`, `shaders/perturb_mandelbrot.comp` (fp32 or fp64 deltas) and
`shaders/perturb_mandelbrot_scaled.comp`.

## Choosing a method

`Viewer::methodFor` in `src/app/App.cpp` picks from the pixel size. "Relative" means
divided by the largest of the center coordinates, the view height and 2.

| Pixel size | Method |
| --- | --- |
| relative > 1e-5 | fp32, iterated directly |
| relative > 1e-13 | df64, iterated directly |
| below that, absolute > 1e-30 | perturbation, fp32 deltas |
| absolute <= 1e-30 | perturbation, scaled deltas |

Fractals without perturbation use fp64 after df64. df64 is kept as long as possible
because it beats perturbation at shallow depths (20 ms against 36 ms at 1e-9).

Scaled deltas are an fp32 mantissa pair with a shared integer exponent. They exist because
fp32 underflows and fp64 runs at 1/64 rate on consumer GPUs: seahorse valley at 1e-31 takes
3 ms scaled and 98 ms in fp64. fp64 deltas remain only as a cross-check.

## The method

One reference orbit Z is iterated on the CPU in `BigFixed`, and stored as doubles. Each
pixel iterates only its difference from it:

    delta' = (2Z + delta) * delta + dc      (Mandelbrot, delta starts at 0)
    delta' = (2Z + delta) * delta           (Julia, delta starts at the pixel offset)

**Rebasing.** When `|Z + delta| < |delta|`, or the reference runs out, the pixel sets
`delta = Z + delta` and restarts at index 0, where Z = 0. This prevents glitches, so there
is no glitch detection.

**Skipping (BLA).** While delta is small the step is linear, so `delta' = A*delta + B*dc`.
Entries for 2^k steps are built by merging pairs, each with a radius R inside which it is
valid. Entry j of level k starts at reference index `1 + j * 2^k`. At a given start index
the radius never grows with the level, so the kernel tests level 0 first and climbs. The
tolerance is 2^-24 for fp32 and scaled deltas, and 2^-53 for fp64.

**Reuse.** `PerturbationEngine::prepare` keeps the reference while panning. It rebuilds it
when the view moves more than 4 view widths, needs more precision or iterations, or the
fractal changes.

### Julia layout

Julia pixels do not start at 0, so there are two orbits in one buffer:

    0 .. baseEnd          critical orbit from Z = 0, the rebase target
    padding (zeros)       table entries touching it have R = 0
    mainStart .. end      orbit of the reference point; pixels start here

`mainStart - 1` is a power of two so that table entries line up with the second orbit.
For the Mandelbrot set there is one orbit, and `mainStart` is 0.

## Limits

| What | Limit | Why |
| --- | --- | --- |
| View height | 1e-290 | `ViewState::height` is a double |
| fp64 deltas, Julia near 0 | about 1e-150 | deltas are squared there and underflow; renders black |
| Julia reference | 40 limbs, 2496 fraction bits | cap in `Perturbation.cpp`; the deepest view needs about 2000 |
| Fractals without perturbation | about 1e-12 | fp64 |

The reference is computed on the UI thread. It is the slowest part of a very deep Julia
view: about 53 ms at 1e-250 with 100,000 iterations.

## Traps

These all happened here.

- **Julia seam near 0.** Precision chosen from the pixel size is not enough for a Julia
  reference passing near 0. Deltas shrink by a factor of 2Z there and can fall below the
  reference's own rounding error. The result was a straight seam, and fp32 and fp64 deltas
  agreed on the wrong picture. `minDeltaScale` now measures the shrinkage and raises the
  precision.
- **Underflow while computing sizes.** Pixel size times shrink factor can be below 1e-308.
  Work with log2 values, as `limbsForLog2Size` does.
- **Stale Z after a rebase.** The scaled kernel caches the current Z in locals. After a
  rebase they must be reset to zero, or the image turns faceted.
- **Squaring a small delta.** `dot(d, d)` underflows long before d does. Compare with the
  max-norm.
- **Constant arrays in GLSL.** `const double` and `const dvec2` arrays indexed at run time
  came back with only fp32 accuracy on the NVIDIA driver. Use functions that return
  literals, as in `apollonian.glsl`.
- **Compiler reordering in df64.** Error-free sums only work if the compiler leaves them
  alone. Keep `precise` on them.
- **Julia constants are floats.** `-0.8` on a slider is really -0.800000011920929. Use the
  float value when computing test points, or they will miss the set.

## Adding another formula

- **Multibrot** (z^n + c) uses the same structure with the binomial expansion of
  `(Z + delta)^n - Z^n`.
- **Burning Ship** is harder. `|Z + delta| - |Z|` has to be split into cases by sign so it
  does not cancel. The fold is not complex-differentiable, so table entries become 2x2 real
  matrices, and each is valid only while no sign flips. Expect shorter skips. The user chose
  to leave this out for now.

Debugging aids: set the environment variable `FV_NO_BLA` to turn off skipping, or
`FV_FORCE_SCALED` to use scaled deltas at any depth. If an artifact survives `FV_NO_BLA`,
the table is not the cause.
