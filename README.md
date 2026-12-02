# Minecraft Animation Tools

Generate Minecraft Java function files from structure NBT in Notepad++. The converter implements the command variants from the linked sheet's **Templates (old version, still works)** tab. It supports gzip-compressed and uncompressed NBT, resolves block states directly from the palette, and uses the first palette when a structure supplies multiple alternatives. It exports block IDs and state properties. Block-entity payloads, such as container inventories and sign text, and saved structure entities are outside the command templates.

## Build and install on Windows

Install Visual Studio with Desktop development with C++, CMake, and vcpkg. From the source directory in an x64 Developer PowerShell:

```powershell
& "$env:VCPKG_ROOT\vcpkg.exe" install zlib:x64-windows-static-md
cmake -S . -B build -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" "-DVCPKG_TARGET_TRIPLET=x64-windows-static-md"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Set `VCPKG_ROOT` to the directory containing `vcpkg.exe` before running those commands. Copy `build\Release\MinecraftAnimationTools.dll` to `<Notepad++ install directory>\plugins\MinecraftAnimationTools\` and restart 64-bit Notepad++.

## Generate a function

1. Open **Plugins → Minecraft Animation Tools → Generate MCFunction** and choose the structure NBT.
2. Enter a function ID such as `build:house/reveal`. The Save As dialog proposes `reveal.mcfunction`. Place it in the datapack at the location corresponding to the ID.
3. Select an operation and fill in the enabled settings. These correspond to the sheet's command variants.

| Operation | How the command uses the block row |
| --- | --- |
| Merge transformations (with block position) | Uses `(block position + translation) × scale` as its translation. |
| Merge transformations (fixed translation) | Uses the supplied translation directly. |
| Summon displays (at origin, translated) | Places each display at the world origin and uses `(block position + translation) × scale` as its translation. |
| Summon displays (at block positions) | Places each display at `world origin + block position × scale`, with zero translation. |
| Set blocks | Places the palette block and its properties at `world origin + block position`. |
| Remove blocks | Sets the block at `world origin + block position` to air. |
| Teleport displays (origin plus block position) | Moves each display to `world origin + block position`. |
| Teleport displays (exact destination) | Moves each display to the same entered destination. |
| Kill displays | Kills entities with the matching coordinate tag. |

Summon adds the sheet's coordinate tags, such as `1-3-2`. Merge, teleport, and kill use those tags to select entities. Enter an optional group tag to tag summoned displays and narrow later selectors. Summon coordinates are formatted to two decimals as in the sheet. The teleport duration field defaults to 0 and accepts 0–59 ticks.

4. Choose a timing mode. **Bottom up** uses local Y, matching the default formula in column N. **Top down** subtracts local Y from the highest occupied Y. **Immediate** gates all rows on score 0. **No timing** emits unconditional row commands and uses 0 for the footer maximum. **Radial distance** uses `floor(sqrt(x*x + y*y + z*z) + random(0, 2))`.
5. For **Custom expression**, use local `x`, `y`, and `z`, numbers, parentheses, `+`, `-`, `*`, `/`, and the functions `floor`, `ceil`, `sqrt`, `abs`, `min`, `max`, and `random(min, max)`. The converter floors the result and requires a nonnegative scoreboard integer with room to add one. Radial and custom random values are sampled during preview and saved with that preview.
6. Click **Preview**, then **Save As**. The generated function always ends with the requested three commands and a one-tick schedule. Timed rows use `Dataman count` to match those commands.

Before invoking the function in Minecraft, create the scoreboard objective and initialize its score if they aren't already present:

```mcfunction
scoreboard objectives add count dummy
scoreboard players set Dataman count 0
```

## Run converter tests on macOS or Linux

With a C++20 compiler, CMake, and zlib development headers installed:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The synthetic fixture exercises both NBT encodings, each command variant, palette properties, timing expressions, filename derivation, the footer, and invalid-input rejection.
