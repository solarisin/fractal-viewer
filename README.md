# fractal-viewer

A local, GPU-accelerated fractal explorer. It currently renders the Mandelbrot,
Julia and Burning Ship sets in real time, and is built to grow to many more fractal types.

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
| Mouse wheel | Zoom at the cursor (hold Ctrl for fine steps) |
| Left drag | Pan |
| `+` / `-` | Zoom at the center |
| `R` | Reset the view |
| `F1` | Show or hide the control panel |
| `F12` | Export a PNG to `exports/` |

The panel selects the fractal and its parameters, iteration limit (automatic by
zoom depth, or fixed), the compute backend and precision, palette and color mapping,
render resolution (above 1x supersamples), and PNG export at up to 8x the window size.

Command-line modes:

```
fractal-viewer --bench                       # GPU vs CPU timings and agreement
fractal-viewer --export out.png --size 3840x2160 --view -0.7436438870371587 0.1318259042053120 1e-9
fractal-viewer --help
```

## Architecture

```
src/
  app/        window, input, ImGui panel, export, benchmark
  core/       ViewState: resolution-independent camera (center + visible height)
  fractals/   FractalDef registry: one entry per fractal type
  render/     GpuRenderer (compute + colorize passes), palettes, shader embedding
  cpu/        SIMD CPU kernels (AVX-512 / AVX2 / scalar, runtime dispatch) + thread pool
shaders/
  escape_time.comp      generic escape-time compute kernel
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
  *Auto* picks a precision from the pixel spacing.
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

\* fp32 is already visibly wrong at this depth. A dash means the image is fully degenerate.

## Roadmap

- Deep zoom past 1e-13: perturbation theory with a high-precision reference orbit
  (CPU, MPFR) and bilinear approximation (BLA) for iteration skipping
- Progressive and tiled refinement, with rendering off the UI thread
- More fractals (Multibrot, Tricorn, Phoenix, Newton, Lyapunov, IFS and flame types, 3D)
- Palette editor, distance-estimation and other coloring methods
- Saved locations and parameter presets
