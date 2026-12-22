# API

Everything is in namespace `yurba::html::render`, printing in `yurba::html::render::print`. `draw` is YurbaDisplay's
`yurba::display::draw` (see its [Drawing](https://github.com/Yurba-Studio/yurba-display/blob/main/docs/06-draw.md)); `IDWrite` types are
[DirectWrite](https://learn.microsoft.com/en-us/windows/win32/directwrite/direct-write-portal) ones.

## `yurba::html::render::container`

`yurba/html/render/container.h`. A `yurba::html::document_container` (see the YurbaHTML [API](https://github.com/Yurba-Studio/yurba-html/blob/main/docs/03-api.md))
that implements fonts and text, drawing, images and SVG, layers and filters, `<canvas>`, video frames (`draw_media`),
`create_element`, `get_media_features` (always `screen`), `get_language` and `link`. It stays
abstract: the host implements `load_image` (starting a download), `import_css`, `get_viewport`, `set_caption`,
`set_base_url`, `on_anchor_click`, `on_mouse_event` and `set_cursor`.

| Member | What it does |
| --- | --- |
| `yurba::html::render::container(std::shared_ptr<yurba::html::render::font_context>)` | A container drawing with these fonts. |
| `make_url(url, base, out)`, `web_font_allowed(url)`, `get_image(url)`, `get_screen_dpi()`, `get_screen_width()`, `get_screen_height()` | Virtual, for the host to override: URL resolution, which web fonts may load, the decoded image of a URL, the screen. |
| `web_font_data(url, bytes)` | A web font file a script fetched itself (`FontFace.load()`): decoded and marked loaded, so the next styling uses it. |
| `draw_document(hdc, child, doc, box, clip, x, y)` | Draws a frame's document with its own container, clipped to `box`. |
| `record_document(doc, box, clip, x, y)` | The same as a `display_list`, leaving the clip to its user. |
| `fill_rect(hdc, pos, color)` | For controls the host draws itself. |
| `trim_layer_cache()`, `trim_idle()`, `release_caches()` | After a frame; between drawings after a quiet while (spare group bitmaps, cached layers, shadows and vector textures not used lately); when the page is hidden. |
| `gpu_cache_report()`, `m_layer_stats` | What the caches hold. |
| `canvas_bitmap(canvas)`, `canvas_snapshot(canvas)` | The bitmap `draw_canvas` draws; a copy later drawing leaves alone, made again only after a change. |
| `set_canvas_sink(sink)`, `canvas_glyphs(...)` | Canvases drawn elsewhere: a canvas made while a sink is set keeps only its state here; its ops, pixels and reads go to the sink, its text laid out here as `glyph_text`. Set before the first canvas. `canvas_glyphs` is the drawing side of `canvas_sink::text`. |
| `filter_image(dc, input, filter, scale)` | Static: a CSS filter as effects on an image; any thread. |
| `lcd_text` | Static `bool`, `true`: `false` turns ClearType off for the process. |

## `yurba::html::render::draw_context`

`yurba/html/render/draw_context.h`. The `hdc` of every drawing call: `draw_context(dc, target, scale, clip)` wraps a
`draw::context` that is between `begin_draw` and `end_draw` on `target`, with `scale` device pixels per CSS pixel and `clip` in device
pixels. Pass its address as `document::draw`'s `hdc`. `lost()` is true when the device was lost while drawing: draw
again. `opaque_fills` lists opaque areas of a transparent root, where text may use ClearType; `skip_until` skips
painting until a composited video's `draw_media`; `backdrops` collects backdrop filters for a host that composites
them itself.

## The device

The device and the per-thread contexts are YurbaDisplay's `yurba::display::draw::device`.
`yurba/html/render/base.h` has `color`, `matrix`, `rect` (YurbaHTML types to `draw` ones), `transform_rect`,
`rounded_rect`, `rounded_box`, `has_radius`, `corners_hidden` and `encode_image` (PNG or JPEG from BGRA).

## Fonts and text

`yurba/html/render/text.h`.

| Type or function | What it is |
| --- | --- |
| `font_context(file_loader)` | DirectWrite collections of the system fonts and the documents' `@font-face` fonts, shared between containers by `std::shared_ptr`. `file_loader` is `bool(const std::string& url, std::string& sfnt)`, called on any thread; it must not hold a page, since fonts outlive pages. |
| `font` | A font: the family list's web and system faces in list order, the standard font, then the system fallback. Measures, draws, gives ink bounds, outlines and shaped `glyph_text`. |
| `glyph_text`, `glyph_run_data`, `text_lines` | Shaped text drawn without the font that shaped it: glyph runs, decorations, `draw` and `outline`. |
| `defer_web_fonts(&deferral)`, `deferred_web_fonts()`, `wait_web_fonts(ctx, urls, timeout_ms)` | Styling without waiting for web font files (see [Architecture](04-architecture.md#fonts-and-text)). |
| `set_font_instance_cache(dir, max_bytes = 64 MB)`, `clear_font_instance_cache()` | Variable font instances kept on disk between runs; call before the first page. Clearing deletes the stored ones; fonts already made stay in use. |
| `new_memory_loader()`, `memory_loader_add(loader, data)` | A DirectWrite loader of font files in memory that lets a file go once nothing uses it. |
| `glyph_fonts_scope` | While one lives on a thread, the font handles `draw_text` and `draw_text_stroke` get there are `glyph_text` pointers: text shaped in another process and sent with a display list. |

## Images

`yurba/html/render/image.h`, `yurba/html/render/image_decoder.h`.

| Type or function | What it is |
| --- | --- |
| `decode_image(data, mime_type, url)` | WIC, or YurbaSVG for SVG; the MIME type and URL are hints. Thread-safe. |
| `is_svg_image(data, mime_type, url)` | Which of the two decodes it. |
| `svg_picture_image(picture)`, `svg_picture_image(picture, scale)` | An inline `<svg>` as an image: shapes if it can be, else pixels; pixels at a scale. |
| `yurba::html::render::image` | Premultiplied BGRA plus a GPU copy made on first draw, shared across threads. `from_pixels`, a lazy `fill` function, `set_remake` (pixels freed once the GPU has them and made again on demand), `bitmap(dc)`, `drop_bitmap()`, `drop_idle_bitmap(now, idle_ms)`, `hand_over(out)` for another process, `version()`, `mark_dirty()`; `vector` for an SVG drawn as shapes. |
| `yurba::html::render::image_cache` | Images by URL: `add_image`, `get_image`, `reserve`/`release` (counted for `data:` URLs), `drop_bitmaps()` (a hidden tab), `drop_idle_bitmaps(idle_ms)`, `stats`. |
| `yurba::html::render::vector_source` | An image that can draw itself as shapes (`can_draw`, `draw`) or render pixels at a size. |

## Tiles

`yurba/html/render/tiles.h`. The document drawn in strips the width of the view ("tiles") on a raster thread.

| Type or function | What it is |
| --- | --- |
| `tile_geometry` | The device generation, tile size and horizontal scroll in device pixels, and the scale. |
| `tile_schedule` | Page thread: damage per tile (`damage`, `damage_all`, `forget`) and `plan(...)`, what to redraw, visible tiles first. |
| `record_tile(doc, geometry, part)` | A tile's `display_list`. |
| `raster_worker(store, fonts, alpha)` | `start()`, then `post(job)` or `post(jobs)` (one paint's jobs, their visible changes shown together); `drop()` before the jobs' page is released; `pending()`; `on_done(seq)` after each job. |
| `tile_store` | The host's side: `old_tile`, `place_tile`, `tiles_placed`, `lock_tiles`/`unlock_tiles` (no frame shows part of a group). |
| `tile_pool` | Recycles bitmaps nobody else holds; single-threaded. |
| `draw_tile_here(...)` | Draws a tile on the calling thread; `false` if the device was lost. |
| `scroll_grid(scale)`, `tile_height(scale)`, `find_tile`, `replace_tile` | Helpers. |

## Printing

`yurba/html/render/print.h`, namespace `yurba::html::render::print`. Every call touches the document, so it runs on the thread that owns it.

```cpp
yurba::html::render::print::job j;                    // A4, 10 mm margins
yurba::html::render::print::labels labels{L"Title", L"https://example.com/"};
HDC printer = nullptr;
if(yurba::html::render::print::ask(owner_hwnd, j, printer))                     // the Windows print dialog
{
    yurba::html::render::print::to_printer(printer, doc.get(), j, labels);
    yurba::html::render::print::end(doc.get());                                 // then lay the document out for its window again
}

HDC pdf = yurba::html::render::print::open(yurba::html::render::print::pdf_printer());          // a PDF file
yurba::html::render::print::to_printer(pdf, doc.get(), j, labels, L"C:\\Users\\me\\Documents\\page.pdf");
yurba::html::render::print::end(doc.get());
```

| Function | What it does |
| --- | --- |
| `begin(doc, job)` | Lays the document out at the paper's content width in print media and returns the `layout`: where each page starts (`tops`, CSS px). |
| `draw_sheet(doc, layout, index, k, bw, bh, labels, bgra)` | One sheet as opaque BGRA at `k` pixels per mm: content, margins and, with `headers`, the date and time, title, URL and "page/pages". |
| `to_printer(hdc, doc, job, labels, output)` | Sends the wanted sheets to a GDI printer DC at most 200 dpi, at the printer's paper size; takes over and deletes the DC; returns the sheets printed. `output` names the PDF printer's file. |
| `end(doc)` | Leaves print media; the caller lays the document out again. |
| `start(hdc, job, title, output, printer_doc&)`, `put_sheet(doc, bgra)`, `finish(doc)` | `to_printer` in two halves, for a document drawn in another process: the printer's side opens the document and gives the sheet size, the document's side draws each wanted sheet, the printer's side prints them. |
| `set_painter(fn)` | Draws a display list on white for `draw_sheet`, for a process whose drawing is done by another one. |
| `ask(owner, job, printer)` | The Windows print dialog; fills the page ranges. |
| `printers(&default_name)`, `open(name)`, `pdf_printer()` | The printers; a printer DC; the localised name of "Microsoft Print to PDF" (found by its driver), empty if it isn't installed. |

A `job` has `paper_w` and `paper_h` (mm; landscape has the wider side as `paper_w`), `margin[4]` (left, top, right,
bottom, mm), `zoom` (0.1 to 2), `backgrounds` (off: print economy), `headers`, `color` (off: grey sheets) and `pages`
(1-based inclusive ranges, empty for all).

## Workers and video

`yurba/html/render/offscreen.h`: `make_offscreen_container(fonts)` is a worker's document container, with real
canvases for `OffscreenCanvas` and nothing else drawn.

`draw_media` and canvas `drawImage` of a video draw a player that is a `yurba::display::video_source`: YurbaHTML-JS's
players are.

Next: [Architecture](04-architecture.md).
