# Adding a fractal

Every fractal is an entry in `src/fractals/Fractals.cpp` (`FractalDef`, declared in
`FractalDef.h`) plus GLSL. The panel, the `--fractal` option and export read that list, so
they need no changes.

First decide which kernel it needs.

## Escape-time fractals

If the fractal iterates `z' = f(z, c)` until `|z|` is large, it plugs into
`shaders/escape_time.comp`.

1. Add `shaders/fractals/<name>.glsl`. `burning_ship.glsl` is a short example. Define:
   - `FRACTAL_DEGREE`: the power of z that dominates when z is large, used for smooth coloring.
   - `void fractal_init(dvec2 p, out CPX z, out CPX c)`: p is the pixel's position.
   - `CPX fractal_step(CPX z, CPX c)`
   - Optionally `FRACTAL_HAS_INTERIOR` and `bool fractal_interior(dvec2 p)`, to skip points
     that provably never escape. Interior pixels cost the full iteration limit, so this
     pays off when a cheap test exists.
2. Use only `CPX` and the `c_*` functions for iterated values. The same source is compiled
   in fp32, df64 and fp64. In df64 a `CPX` is a `vec4`, so `z.x * z.x` compiles there and
   gives the wrong answer.
3. If you need a new operation, add it to all three files in `shaders/precision/`.
4. Add the `FractalDef`: `id`, `name`, `shaderPath`, `defaultView` (center and visible
   height) and `params`. Parameters become sliders and arrive as `u_params[0..7]`.

## Everything else

A fractal that is not escape-time gets its own kernel, named in `FractalDef::kernel`. The
Apollonian gasket (`shaders/apollonian.comp`) is the example. A kernel must:

- declare the same uniforms and output image as `escape_time.comp`, and use a 16x16
  local size
- add `u_tileOffset` to the invocation ID and return if the pixel is outside `u_size`,
  because frames are dispatched in tiles
- write one float per pixel: a color value of 0 or more, or -1 for interior

`shaderPath` must still name an existing file. It replaces the fractal marker, and is a
good place for constants.

The color mapping expects escape-time-sized numbers (tens to thousands). The gasket
multiplies its generation count by 6 so that neighbors get different colors.

## Optional: CPU kernel

`FractalDef::cpuRow` renders one row in fp64. Only the Mandelbrot set has one, in
`src/cpu/MandelbrotKernels.cpp`, with AVX-512, AVX2 and scalar versions chosen at run time.
Keep the scalar version: the program must run on any x86-64 CPU. Without a CPU kernel the
panel disables the backend choice.

## Optional: deep zoom

Without it, a fractal stops at a view height of about 1e-12, where fp64 runs out. Going
deeper means a perturbation formula, which is specific to each fractal. See
[deep-zoom.md](deep-zoom.md).

## Finish

- Add the id to the `--fractal` help text in `src/main.cpp`.
- Add views to `runBench()` in `src/app/App.cpp`. Those entries refer to fractals by index
  in the list, so append new fractals at the end.
- Add reference views to `scripts/check-views.ps1` (see [verifying.md](verifying.md)).
- Compare fp32, df64 and fp64 on the same deep view. The gasket looked perfect at normal
  zoom while its constants were only accurate to fp32.
