# Verifying a change

There are no unit tests and no CI. Rendering needs a real GPU with OpenGL 4.6, so checks
run on the user's Windows machine, not in the build container.

## 1. Reference views

```powershell
./scripts/check-views.ps1                                  # uses build/dev
./scripts/check-views.ps1 -Exe build/win-release/fractal-viewer.exe
```

This renders a fixed set of views and compares each with the PNG in `docs/reference/`. A
view fails when more than 2% of the sampled pixels differ visibly. Results go to
`build/check-views/`; look at the images for anything that fails.

The images were made on an RTX 5080. Pixels near the boundary are chaotic, so another GPU
or driver can change some of them without anything being wrong.

If a change is meant to alter the output, look at the new images first, then run with
`-Update` and say so in the commit. Never update just to make a failure go away.

## 2. Cross-check precisions

A reference image only shows that nothing changed. For new math, compare methods that fail
in different ways:

| Question | Compare |
| --- | --- |
| Is a direct kernel right? | `--precision df64` against `double` |
| Is perturbation right at moderate depth? | `perturbation` against `df64`, down to 1e-10 |
| Are scaled deltas right? | `perturbation` against `perturbation-fp64` below 1e-30 |
| Is the skip table right? | the same view with and without `FV_NO_BLA` |

What to expect:

- Up to about 12% of pixels can differ in busy Mandelbrot and Julia views, because orbits
  are chaotic. The pictures should still look the same. Blocks, straight seams, facets and
  flat areas are bugs.
- Two modes that share code can agree and both be wrong. The Julia seam did this. When
  something looks odd, check a few points with independent high-precision arithmetic.
- Pick views with detail in them. A flat image matches everything.

Views that keep their detail at every depth:

- Mandelbrot at c = i: `--view 0 1 1e-100`
- Julia with k = i, at 0: `--fractal julia --params 0,1 --view 0 0 1e-100`

## 3. Speed

```powershell
Start-Process build/dev/fractal-viewer.exe --bench -RedirectStandardOutput bench.txt -Wait -NoNewWindow
```

The release .exe is a windowed program, so a plain call returns before it finishes. The
README has reference timings. Close other viewers first; they share the GPU. "agree CPU" is
the share of pixels matching the fp64 CPU kernel, and it drops with depth even when the
kernel is fine (86% for fp64 at 1e-11).

## 4. By hand

Nothing automated covers these. Ask the user, or say they are untested:

- mouse: wheel zoom, drag to pan, click to center and lock, right-click to unlock
- the panel: sliders, fractal and palette choices, export button
- how it feels: frame pacing and the low-resolution preview while moving
