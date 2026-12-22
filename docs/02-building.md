# Building

YurbaHTML-Render is one static library, built with CMake and Ninja:

| Target | Header | What it has |
| --- | --- | --- |
| `yurba-html-render` | `yurba/html/render/container.h`, `yurba/html/render/draw_context.h`, `yurba/html/render/base.h`, `yurba/html/render/text.h`, `yurba/html/render/image.h`, `yurba/html/render/tiles.h`, `yurba/html/render/offscreen.h`, `yurba/html/render/image_decoder.h`, `yurba/html/render/print.h` | The container, fonts, images, tiles, printing |

`yurba-html-render` brings `yurba-html` (with `yurba-svg`), `yurba-display-draw` and `yurba-display-image` with it. The
sources pull in `winspool` and `comdlg32` with `#pragma comment(lib)`.

## Requirements

| Name | Version | Where |
| --- | --- | --- |
| Visual Studio | 2026 18.11 LTSC or 18.12+ with "Desktop development with C++" (MSVC Build Tools 14.52+, v145; CMake and Ninja come with it) | https://visualstudio.microsoft.com/ |
| CMake | 3.28+ | with Visual Studio |
| YurbaHTML | the workspace's | the sibling folder `..\YurbaHTML`, or downloaded (below) |
| YurbaDisplay | the workspace's | the sibling folder `..\YurbaDisplay`, or downloaded: the drawing device |

Without the sibling projects, they are downloaded from GitHub (see
[Build system](https://github.com/Yurba-Studio/yurba-html/blob/main/docs/06-build-system.md#how-projects-find-each-other)). The library needs neither V8 nor
ANGLE. VP8 and VP9 in WebCodecs need the "VP9 Video Extensions" package at run time.

## Building from source

```
cmake --preset x64-release
cmake --build --preset x64-release
```

Run it from a "Developer PowerShell for VS 2026" of the architecture you build (x64, or x86 for `x86-lite`).
`..\YurbaHTML\cmake\cmake-build.ps1 -Preset x64-release`, run from this folder in a normal PowerShell, sets up the
environment itself. The output is `build\<preset>\yurba-html-render.lib` and `build\<preset>\YurbaHTML-RenderConfig.cmake`.

The presets are the same as in every Yurba project: `x64-release`, `x64-lite`, `x86-lite`, `x64-debug`,
`x64-memcheck`, `x64-fuzzer`, `x64-ltcg` (see [Build system](https://github.com/Yurba-Studio/yurba-html/blob/main/docs/06-build-system.md#presets)). Every
preset uses the DLL release CRT ([`/MD`](https://learn.microsoft.com/en-us/cpp/build/reference/md-mt-ld-use-run-time-library),
in Debug too); a program that links the library must use the same CRT. The code and the headers are C++23.

## Using it from another CMake project

A project of the Yurba workspace names it with `yurba_require(YurbaHTML-Render)`, which configures and builds
`YurbaHTML-Render\build\<preset>` when needed. Any other project links a build made with a preset:

```cmake
find_package(YurbaHTML-Render CONFIG REQUIRED PATHS path/to/YurbaHTML-Render/build/x64-release NO_DEFAULT_PATH)
target_link_libraries(my_app PRIVATE yurba-html-render)
```

The config loads the configs of YurbaHTML and YurbaDisplay too. `YURBA_CRT_DLLS` lists the CRT DLLs the build used, to
copy next to the program.

Next: [API](03-api.md).
