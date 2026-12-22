# fractal-viewer

A local, GPU-accelerated fractal explorer. It renders the Mandelbrot, Julia and
Burning Ship sets and the Apollonian gasket in real time, zooms the Mandelbrot and
Julia sets to about 1e-290 using perturbation with bilinear approximation, and is
built to grow to many more fractal types.

## Building

The build runs entirely in Docker. The container cross-compiles a native Windows
x64 executable with [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) (clang,
lld, libc++), so the only thing the host needs is Docker. The .exe is statically
linked and runs directly on Windows, using the host GPU driver.

```powershell
./scripts/build.ps1            # release build -> build/win-release/fractal-viewer.exe
./scripts/build.ps1 -Run       # build and launch
./scripts/build.ps1 -Config debug
```

VS Code users can also open the folder in the dev container (`.devcontainer/`) and
build with the CMake presets `win-release` / `win-debug`.

Dependencies (GLFW, Dear ImGui, glad, stb) are fetched by CMake at pinned versions
and verified by SHA-256.

## Using it

| Input | Action |
| --- | --- |
| Mouse wheel | Zoom at the cursor, or at the center while locked (hold Ctrl for fine steps) |
| Left drag | Pan (keeps the lock) |
| Left click | Center the view on that point and lock the zoom to it |
| Right click | Unlock the zoom |
| `+` / `-` | Zoom at the center |
| `R` | Reset the view and unlock |
| `F1` | Show or hide the control panel |
| `F12` | Export a PNG to `exports/` |

The panel selects the fractal and its parameters, iteration limit (automatic by
zoom depth, or fixed), the compute backend and precision, palette and color mapping,
render resolution (above 1x supersamples), and PNG export at up to 8x the window size.

Command-line modes:

```
fractal-viewer --bench                       # GPU vs CPU timings and agreement
fractal-viewer --export out.png --size 3840x2160 --view -0.743643887037158704752191506114774 0.131825904205311970493132056385139 1e-25
fractal-viewer --view 0 1 1e-200            # start the viewer at a location (Copy location in the panel)
fractal-viewer --help
```

## Architecture

```
src/
  app/        window, input, ImGui panel, export, benchmark
  core/       ViewState: resolution-independent camera (arbitrary-precision center + visible height)
  perturb/    BigFixed arbitrary-precision numbers, reference orbits, BLA tables
  fractals/   FractalDef registry: one entry per fractal type
  render/     GpuRenderer (compute + colorize passes), palettes, shader embedding
  cpu/        SIMD CPU kernels (AVX-512 / AVX2 / scalar, runtime dispatch) + thread pool
shaders/
  escape_time.comp      generic escape-time compute kernel
  apollonian.comp       Apollonian gasket kernel (repeated circle inversion)
  perturb_mandelbrot.comp  perturbation + BLA kernel (fp32 or fp64 deltas)
  perturb_mandelbrot_scaled.comp  same, with fp32 mantissa + int exponent deltas
  precision/*.glsl      complex arithmetic in fp32, df64 (double-float) or fp64
  fractals/*.glsl       per-fractal init/step functions
  colorize.vert/.frag   palette mapping + supersample resolve
```

- **Two-pass rendering.** A compute pass writes smooth (continuous) iteration counts
  to an R32F texture, and a fragment pass maps them through a palette. Changing colors
  never recomputes the fractal.
- **Pluggable fractals.** A fractal is a small GLSL file written against an abstract
  complex-number API (`c_add`, `c_sqr`, `c_abs`, ...), plus a `FractalDef` entry with
  its default view and parameters. The panel builds its sliders from that entry. The
  same fractal source compiles at every precision.
- **Precision ladder.** fp32 for shallow views; **df64** (each real is an unevaluated
  sum of two floats, roughly 47 mantissa bits) for deeper views; native fp64 beyond that. Consumer
  GPUs run fp64 at 1/64 rate, so df64 is about 4x faster than native fp64 on an RTX 5080.
  Past that, the Mandelbrot and Julia sets switch to perturbation (below). *Auto* picks the
  method from the pixel spacing.
- **Deep zoom.** The view center is a fixed-point `BigFixed` number whose precision grows
  with zoom. One reference orbit is iterated on the CPU at that precision, and every pixel
  iterates only its difference from it, `delta' = (2Z + delta) delta + dc`, in fp32 while the
  pixel spacing is above 1e-30. Deeper than that, fp32 would underflow, so each delta
  carries an fp32 mantissa plus a separate integer exponent ("scaled" deltas). That keeps
  deep frames at fp32 speed instead of falling back to fp64, which runs at 1/64 rate. A bilinear-approximation table skips up to thousands of
  iterations at a time while the step stays linear. When the pixel's orbit passes closer
  to zero than its delta, the pixel rebases onto the start of the reference orbit, so
  glitches never need detecting. The reference and table are reused while you pan, and
  rebuilt only when the view moves far, deepens past their precision, or needs more iterations.
- **Julia deep zoom.** Same kernels, with `delta' = (2Z + delta) delta`: a delta starts
  at the pixel's offset and there is no dc term. The reference buffer holds the critical
  orbit (0, k, k^2 + k, ...) first, which pixels rebase onto, and then the orbit of the view
  center. Near the critical point deltas get squared, so they can fall far below the pixel
  size; the reference precision is raised to match (up to about 2500 bits), and only scaled
  deltas have the range for it. fp64 deltas underflow there below about 1e-150.
- **Apollonian gasket.** Not an escape-time fractal, so it has its own kernel. Each pixel is
  inverted in the circle around the gap it sits in until it lands in one of the four
  starting circles; the number of inversions is the generation, which sets the color. It
  uses the same fp32/df64/fp64 ladder and zooms to about 1e-12.
- **CPU path.** fp64 SIMD kernels with masked lanes, two vectors in flight per loop for
  FMA latency hiding, and a persistent thread pool. The CPU path is the reference
  implementation for `--bench`.
- **Hybrid graphics.** The executable exports `NvOptimusEnablement` /
  `AmdPowerXpressRequestHighPerformance` so laptops run it on the discrete GPU.

### Benchmark (RTX 5080 Laptop, Ryzen 9 9955HX3D, 1920x1080)

| View | CPU AVX-512 fp64 | GPU fp32 | GPU df64 | GPU fp64 |
| --- | ---: | ---: | ---: | ---: |
| Overview, 1k iterations | 2.4 ms | 0.23 ms | 0.73 ms | 3.1 ms |
| Seahorse valley 1e-4, 3k iterations | 7.9 ms | 0.40 ms* | 2.7 ms | 12.6 ms |
| Seahorse valley 1e-9, 8k iterations | 40.6 ms | — | 17.5 ms | 69.0 ms |

Deep zoom (perturbation + BLA, same machine and resolution), at the Misiurewicz point c = i:

| Depth | Scaled fp32 deltas | fp64 deltas | Reference orbit | BLA table |
| --- | ---: | ---: | ---: | ---: |
| 1e-30, 20k iterations | 2.1 ms | 9.3 ms | 1.5 ms (192 bits) | 0.6 ms |
| 1e-100, 50k iterations | 2.2 ms | 9.6 ms | 3.8 ms (448 bits) | 1.4 ms |
| 1e-250, 100k iterations | 2.0 ms | 10.1 ms | 10.1 ms (960 bits) | 1.9 ms |

Julia set for k = i, zoomed into the critical point 0 (on the set, detailed at every depth):

| Depth | Scaled fp32 deltas | Reference orbit | BLA table |
| --- | ---: | ---: | ---: |
| 1e-30, 20k iterations | 2.6 ms | 4.4 ms (320 bits) | 0.9 ms |
| 1e-100, 50k iterations | 2.4 ms | 14.7 ms (768 bits) | 2.1 ms |
| 1e-250, 100k iterations | 2.7 ms | 52.9 ms (1792 bits) | 3.9 ms |

Seahorse valley at 1e-31 with 20k iterations takes 2.9 ms with scaled deltas and 98 ms
with fp64 deltas. These were measured with another viewer window open, so they run a little high.

\* fp32 is already visibly wrong at this depth. A dash means the image is fully degenerate.

## Working on the code

[AGENTS.md](AGENTS.md) has the build rules and conventions, for people and coding agents. It links to
guides on [adding a fractal](docs/adding-a-fractal.md), [deep zoom](docs/deep-zoom.md) and
[verifying a change](docs/verifying.md).

## Roadmap

- Zoom past 1e-290: the view height is still a double (the scaled deltas already go deeper)
- Perturbation for more formulas (Burning Ship, Multibrot), and a CPU AVX-512 perturbation path
- Reference orbit off the UI thread, Karatsuba multiplication for very deep references
- Progressive and tiled refinement, with rendering off the UI thread
- More fractals (Multibrot, Tricorn, Phoenix, Newton, Lyapunov, IFS and flame types, 3D)
- Palette editor, distance-estimation and other coloring methods
- Saved locations and parameter presets
