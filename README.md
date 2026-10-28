# TrapLogic

VST3 synthesizer. The CMake build pins JUCE to commit `f8f8864172464b9adf9eba6101e1f784838d1597` (tag 9.0.0).

## Configure and build

Linux, from a new build directory:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target MySynth_VST3
```

Windows uses the Visual Studio 2026 preset, which requires CMake 4.2 or newer:

```
cmake --preset default
cmake --build --preset release
```

`FilterLevelCheck` is excluded from the default build. Build it explicitly with `cmake --build <build> --config Release --target FilterLevelCheck`.

## Local JUCE checkout

Pass `-DJUCE_PATH=` to compile against a local JUCE tree instead of the pinned commit:

```
cmake -S . -B build -DJUCE_PATH=C:/path/to/JUCE
```

CMake prints a warning naming that path. The warning means the local checkout overrides pinned JUCE 9.0.0.

## Existing build directories

Build directories created before this pin can still have `JUCE_PATH=C:/JUCE` in `CMakeCache.txt`. CMake keeps that cached value, so the next configure would keep using `C:/JUCE` and would warn. The first configure after this change needs a fresh cache:

```
cmake --preset default --fresh
```

Deleting the `build/` directory and configuring again does the same thing. Omit `-DJUCE_PATH` when you want the pinned commit.
