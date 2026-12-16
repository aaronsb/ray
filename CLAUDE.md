# Working on Ray

From the repository root, configure with `cmake -S . -B build` and build
with `cmake --build build --parallel`. The [README](README.md) lists
dependencies and the interactive examples.

- Run `ctest --test-dir build --output-on-failure` for the loader, editor,
  simulation, version and available shader checks.
- Run `./build/scenecheck scenes/showcase/dragon.scene --dump` to inspect
  expanded scene data without a GPU.
- Run `./build/ray --view --scene scenes/physics/pendant.scene` for a standalone
  preview. Omit `--view` for the editor. **Ctrl+Shift+P** captures the view.
- Run `python3 tests/light_field.py` and `python3 tests/images.py` on a Vulkan display
  for the GPU regressions. The image tests use Pillow.

See [architecture](docs/architecture.md) for the CPU and shader boundaries
and [light field](docs/light-field.md) for the sampling and invalidation rules.
The [decision records](docs/adr/README.md) preserve earlier designs.
