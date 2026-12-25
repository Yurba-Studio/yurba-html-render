# Architecture

## The pieces

```mermaid
flowchart LR
    D["document::draw(hdc)<br/>hdc = yurba::html::render::draw_context*"] --> C["yurba::html::render::container"]
    C --> DC["yurba::display::draw::context"] --> B["target bitmap"]
    C --> F["yurba::html::render::font_context (DirectWrite)"]
    C --> I["images (WIC, YurbaSVG)"]
    C --> V["video frames (yurba::display::video_source)"]
    G["yurba::display::draw::device (YurbaDisplay)<br/>Direct2D, display::gpu or software"] --> DC
    TS["tile_schedule"] --> RW["raster_worker<br/>display lists → tile bitmaps"] --> ST["tile_store (the host)"]
```

The `hdc` the engine passes around is a `yurba::html::render::draw_context*`: the drawing context, the current transform, the
targets and clips pushed on it, and per-frame state.

## Source layout

| Folder in `src/` | What is there |
| --- | --- |
| (top) | `container.cpp`: the calls of `document_container`, passed on to the parts in `container_parts.h`; `system_settings.cpp`: system colours, dark theme, text case; `offscreen_container.cpp`: a worker's container |
| `text/` | `font` (the family list, shaping, drawing), `font_context` and its disk cache of variable font instances, `page_fonts` (a container's fonts by description), web fonts, font files in memory |
| `paint/` | `draw_context`, backgrounds and gradients, borders, box shadows, images and `border-image`, text, path building |
| `layers/` | The clip stack, groups and filters (`layer_stack`), cached layers, kept filter results, the pool of group bitmaps |
| `canvas/` | `<canvas>` 2D: `canvas.cpp` (a canvas, its state and the choice of the command), `canvas_path`, `canvas_paint` (fill, stroke, shadows, images), `canvas_text`, `canvas_pixels`; `canvas_set`: a container's canvases |
| `images/` | Images and their GPU copies, the decoder, SVG; `svg_page`: an SVG file with HTML in it (`<foreignObject>`), laid out and drawn as a page in memory |
| `tiles/` | Damage and the choice of what to redraw, the raster thread |
| `print/` | `print.cpp`: pages and sheets; `printer.cpp`: the print spooler |

A header next to the sources belongs to the library alone; what hosts use is in `include/yurba/html/render/`.

Web font decoding (WOFF, WOFF2) is portable and lives in YurbaHTML (`yurba/html/font_decoder.h`, `yurba/html/sfnt.h`).

## The device

Drawing uses YurbaDisplay's device (`yurba::display::draw::device`): its backends, adapter choice, WARP fallback and
lost-device generations are described in YurbaDisplay's [Architecture](https://github.com/Yurba-Studio/yurba-display/blob/main/docs/04-architecture.md#drawing-on-direct2d).
Every GPU resource here is tagged with the generation it was made in, and resources of an older one are never used.

## COM

Pictures are decoded on the system thread pool, so the decoder never initializes COM on the calling thread: it keeps
the multithreaded apartment alive for the process instead (`CoIncrementMTAUsage`). A pool worker left in the MTA breaks
later pool tasks that need their own apartment; the shell's Save dialog waited for one forever. Code that runs on
threads it doesn't own leaves COM as it found it.

## Fonts and text

A `font_context` owns DirectWrite collections: the system fonts plus the documents' `@font-face` fonts, decoded by
YurbaHTML and loaded from memory. Text widths are cached per font. One context for every container that shows the same
documents reuses decoded web fonts and measurements.

A thread may style without waiting for web font files: `defer_web_fonts(&deferral)` starts it and a null pointer ends
it. A missing file starts downloading, the fallback is used meanwhile, and the skipped URLs and families are collected.
The host then calls `wait_web_fonts(context, urls, timeout_ms)` for all of them at once and restyles those families.
This serves a document thread's first styling, frames, and the shown page after its load.

Variable font instances take milliseconds each to make, and a page may need many, so they can be kept on disk between
runs (`set_font_instance_cache`). `draw_text_stroke` (`-webkit-text-stroke`) strokes the geometry of the shaped glyph
runs, which canvas `strokeText` uses too.

## Images and SVG

A large raster picture keeps the bytes of its file, not its pixels: once the GPU copy is made the pixels are freed
(`image::set_remake`), and when the GPU copy is needed again after it went, the file is decoded once more on the
thread that draws. The GPU copy goes with a hidden tab (`drop_bitmap`), when it was not drawn for a while
(`drop_idle_bitmaps`) and with a lost device. Animated images keep their frames and a timeline.

YurbaSVG parses an SVG document and lays it out; what draws it depends on its size:

- It is recorded once as drawing commands (`yurba::svg::Document::record`) and drawn as geometry and effects by
  `yurba-svg-draw`, sharp at any size. Pixels are made only when something asks for them (a repeated background, `border-image`,
  a canvas).
- Direct2D tessellates geometry on the CPU at every draw, so a large image drawn again within a second (the tiles of
  one repaint, or the frames of something animated above it) is drawn once into a GPU texture and copied from it
  (`image_painter::texture_of`); `trim_idle` frees the texture when the draws stop. Geometry realizations are not used: the first
  one makes Direct2D take about 23 MB.
- A document of more than 4000 commands or 60000 points is rasterised by YurbaSVG on the CPU at the needed size, a few
  sizes kept.

## Layers and filters

`push_layer` uses layers of the drawing context or offscreen bitmaps for opacity, transforms, masks, isolation and `mix-blend-mode`.
`begin_cached_layer` keeps a subtree's bitmap between frames while its version doesn't change. The bitmap is made for
the bounds it was given then and only its size is compared later, so the caller puts where the bounds start into the
version: a child that moves inside the layer moves them.

Filters render the content into an offscreen bitmap and run effects on it. A blur needs the content around
each pixel, so that bitmap is the painted area with a margin, and while it is drawn it is the painted area for
everything inside (`paint_clip` in `push_filter`); a nested layer sized without the margin darkened the blur along the
edges of every repainted part.

Small filter results are kept (up to 256×256 device pixels each, 2 MB in all, dropped after 3 s unused). The caller
passes a key and a version: for a box, a hash of up to 32 boxes of its subtree (styles, paint versions, positions, SVG
sources), 0 ("don't keep") for text, animations, scrolling boxes, pictures and replaced content other than SVG; for a
text shadow, the text, font, colour and blur. A result is stored only the second time the same version is drawn whole,
so content that changes every frame never fills the cache, and is reused while the version, the scale and the pixel
phase stay the same, from any drawing context.

## Canvas

Each `<canvas>` is a bitmap; the script layer sends recorded `canvas_call`s (`canvas_op`) and reads pixels
back (`canvas_read`, `canvas_encode`). `canvas_decode` makes a canvas from an encoded picture's bytes (WIC, or YurbaSVG
for SVG): a worker has no `<img>`, so its `createImageBitmap(Blob)` decodes this way.

## Video

`draw_media` draws the current frame of a `display::video_source` (a player of YurbaHTML-JS) as a bitmap made from
its texture; the bitmap stays with the player until the texture changes. Canvas `drawImage` of a video does the same.

## Tiles

The document thread records damage per tile in `tile_schedule`, which decides what to redraw: visible tiles first;
partial damage of off-screen tiles waits up to half a second, so animations keep their frame rate. `raster_worker`
replays the engine's display lists into tile bitmaps on its own thread, with its own drawing context. The jobs of one
paint reach the screen together (`lock_tiles`/`unlock_tiles`): no frame shows half of a change. A host that doesn't need
this draws the whole document straight into a bitmap or a window's frame.

## Printing

`begin` lays the document out at the paper's content width and computes the page breaks: each page ends at the lowest
point in its bottom half that cuts no line of text and no replaced element shorter than the page. Backgrounds are left
out unless `job.backgrounds` is set, and the document's media queries are evaluated again: the host's
`get_media_features` reports `media_type_print` while it prints. A PDF is written by the print spooler service after
the job ends, so it appears with a delay, and only in folders the service can write to (`%TEMP%` and Documents work; an
app's `%APPDATA%` folder does not).

## Environment variables

The library reads them when it first needs them, so they are set before the process starts drawing.

| Variable | Effect |
| --- | --- |
| `YURBA_HTML_SVG=raster` | Every SVG is a bitmap from YurbaSVG's rasterizer |
| `YURBA_HTML_EXTRA_FONTS=<file;file...>` | Load font files as if they were installed |
| `YURBA_HTML_LAYER_CACHE=0` | Turns off the layer cache (for bisecting drawing bugs); `YURBA_DRAW_SHADOW_CACHE=0` does the same for the box shadows YurbaDisplay keeps |
| `YURBA_HTML_FILTER_CACHE=0` | Turn off the kept filter results |
| `YURBA_HTML_FILTER_CACHE_LOG=<file>` | One line per filter draw: key, version, size and what the cache had (`empty`, `version`, `same`) |
| `YURBA_HTML_KEEP_PIXELS=1` | Decoded pictures stay in memory after the GPU has them |
| `YURBA_HTML_TEST_NO_REMAKE=1` | A picture whose pixels were freed is not decoded again (see [Testing](05-testing.md)) |

The device's variables (`YURBA_DRAW`, `YURBA_DISPLAY_GPU`, `YURBA_DISPLAY_D2D`) are YurbaDisplay's.

Next: [Testing](05-testing.md).
