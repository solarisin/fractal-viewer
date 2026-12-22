# Agent guide

A Windows fractal explorer: C++20, OpenGL 4.6 compute shaders, Dear ImGui. Read
[README.md](README.md) for what it does and how the source is laid out. This file has
the rules, and the docs below have the detail.

- [docs/adding-a-fractal.md](docs/adding-a-fractal.md): the steps, and which kernel to use
- [docs/deep-zoom.md](docs/deep-zoom.md): perturbation math, precision limits, known traps
- [docs/verifying.md](docs/verifying.md): how to check a change

## Rules

- **Build only in Docker.** Do not install compilers, CMake or Python on the host, and do
  not assume they are there. The container cross-compiles a Windows .exe that runs on the
  host's GPU driver.
- **Do not kill a running viewer.** An open `fractal-viewer.exe` locks its build folder and
  the link step fails. Build into `build/dev` instead (below), or ask the user to close it.
- **Speed is a goal of the project.** Measure with `--bench` before and after touching a kernel.
- **Keep dependencies pinned.** Everything in `CMakeLists.txt` and the Dockerfile has a
  version and a SHA-256.

## Build

The user's build, into `build/win-release/`:

```powershell
./scripts/build.ps1
```

A side build that works while the viewer is open, into `build/dev/`. The first line is
needed once, and again if the CMake files change in a way Ninja does not pick up:

```powershell
docker run --rm -v "${PWD}:/src" -w /src fractal-viewer-build cmake --preset win-release -B build/dev
docker run --rm -v "${PWD}:/src" -w /src fractal-viewer-build cmake --build build/dev
```

`build.ps1` creates the `fractal-viewer-build` image. Run these from PowerShell: Git Bash
rewrites the `/src` paths and the mount fails.

New `.cpp` files must be added to `CMakeLists.txt`. New shaders are picked up by a glob and
embedded in the .exe, so a shader edit needs a rebuild. Shaders compile at run time, so a
clean build says nothing about GLSL errors: run the program.

## Conventions

- Namespace `fv`, 4-space indent, lines up to about 120 columns, trailing underscore on
  private members, `kName` for constants, `u_name` for uniforms.
- Comments explain why, or state the math. They do not restate the code.
- Files use LF (`.gitattributes` enforces it).
- Kernels write one float per pixel: a non-negative color value, or -1 for points inside
  the set. Colors are applied in a second pass, so kernels know nothing about palettes.
- Row 0 of every buffer is the bottom of the image.
- Shader templates contain marker lines such as `//@PRECISION@`. The host replaces the
  first match, so never write a marker's exact text in a comment above it.

## Before you finish

1. Run `./scripts/check-views.ps1`, and `--bench` if a kernel changed.
2. Say what you did not test. Mouse and panel behavior has no automated check.
3. Update the README or these docs if the change makes them wrong.
