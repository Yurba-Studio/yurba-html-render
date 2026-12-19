# YurbaHTML-Render

The YurbaHTML engine on Windows: `document_container` on YurbaDisplay's drawing, DirectWrite and WIC, tiled drawing and printing

[Documentation](docs/index.md) ⋅ [Getting started](docs/01-start.md) ⋅ [Building](docs/02-building.md) ⋅ [API](docs/03-api.md)

```cpp
#include <yurba/html/render/container.h>

auto fonts = std::make_shared<yurba::html::render::font_context>(load_font_file);   // shared by every container
page_container container(fonts);                                    // a yurba::html::render::container with the host's part
auto doc = yurba::html::document::createFromString(html, &container);
doc->render(width);

yurba::html::render::draw_context ctx(dc, target_bitmap, scale, device_clip);       // inside begin_draw/end_draw
doc->draw((yurba::html::uint_ptr) &ctx, 0, 0, &visible);
```

## What it has

- **Drawing**: fills, gradients, borders, `border-image`, shadows, clips, layers, filters, blend modes and masks with
  YurbaDisplay on Direct2D (the default), Direct3D 11, Direct3D 12 or Vulkan, or in software; cached layers, shadows and
  small filter results; lost devices recreated.
- **Text**: system fonts, `@font-face` with `unicode-range`, fallback fonts in Chrome's order, variable fonts with
  instances kept on disk, ClearType, `-webkit-text-stroke`, styling without waiting for web fonts.
- **Images**: PNG, JPEG, GIF (animated), WebP, ICO, BMP and more through WIC; pixels freed once the GPU has them and
  decoded again when needed; SVG through YurbaSVG, drawn as geometry.
- **`<canvas>` 2D** and video frames from YurbaHTML-JS's players.
- **Tiles**: the document drawn in strips on a raster thread from display lists, visible changes shown together.
- **Printing**: pagination, sheets with headers and footers, the Windows print dialog, printers and PDF files, and
  the sheets drawn in one process and printed in another.

A program links `yurba-html-render`; it brings YurbaHTML, YurbaSVG and YurbaDisplay's drawing with it.

## Build and test

```
cmake --preset x64-release
cmake --build --preset x64-release
```

The library has no test program of its own: see [Testing](docs/05-testing.md).
