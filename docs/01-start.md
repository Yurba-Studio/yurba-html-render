# Getting started

## A whole program

A window that shows a small page, laid out again at the window's width whenever it is resized.

```cpp
#include <yurba/html/render/container.h>
#include <yurba/display/draw.h>

class page_container : public yurba::html::render::container
{
public:
    HWND hwnd = nullptr;
    using yurba::html::render::container::container;

    // the host's part: no images, no style sheets, no links
    void load_image(const char*, const char*, bool) override {}
    void import_css(std::string&, const std::string&, std::string&) override {}
    void get_viewport(yurba::html::position& viewport) const override
    {
        RECT rc;
        GetClientRect(hwnd, &rc);
        viewport = yurba::html::position(0, 0, int(rc.right), int(rc.bottom));
    }
    void set_caption(const char*) override {}
    void set_base_url(const char*) override {}
    void on_anchor_click(const char*, const yurba::html::element::ptr&) override {}
    void on_mouse_event(const yurba::html::element::ptr&, yurba::html::mouse_event) override {}
    void set_cursor(const char*) override {}
};

static std::unique_ptr<page_container> g_page;
static yurba::html::document::ptr g_doc;
static std::unique_ptr<yurba::display::draw::window_surface> g_surface;

static void paint(HWND hwnd)
{
    RECT rc;
    GetClientRect(hwnd, &rc);
    if(rc.right <= 0 || rc.bottom <= 0) return;
    if(!g_surface->prepare(rc.right, rc.bottom)) return;
    g_doc->render(int(rc.right));
    yurba::display::draw::context* dc = g_surface->begin_draw();
    if(!dc) return;
    dc->clear({1, 1, 1, 1});
    {
        yurba::html::render::draw_context ctx(*dc, g_surface->frame(), 1.0, {0, 0, float(rc.right), float(rc.bottom)});
        yurba::html::position visible(0, 0, int(rc.right), int(rc.bottom));
        g_doc->draw((yurba::html::uint_ptr) &ctx, 0, 0, &visible);
    }
    if(g_surface->end_draw()) g_surface->present();   // false: the device was lost, the next paint redraws all
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch(msg)
    {
    case WM_SIZE: paint(hwnd); return 0;
    case WM_PAINT: ValidateRect(hwnd, nullptr); paint(hwnd); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
    WNDCLASSW wc = {};
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"page";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowW(L"page", L"Hello", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 640, 400,
                              nullptr, nullptr, inst, nullptr);

    auto fonts = std::make_shared<yurba::html::render::font_context>(nullptr);   // no web font files
    g_page = std::make_unique<page_container>(fonts);
    g_page->hwnd = hwnd;
    g_doc = yurba::html::document::createFromString(
        "<h1 style='color:teal'>Hello</h1><p>Drawn by YurbaDisplay, laid out at the window's width.</p>", g_page.get());
    g_surface = yurba::display::draw::device::get().create_window_surface(hwnd);

    ShowWindow(hwnd, show);
    MSG m;
    while(GetMessageW(&m, nullptr, 0, 0))
    {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}
```

## What it does

- `yurba::html::render::container` implements every drawing, text, image and canvas call of `yurba::html::document_container`.
  The host adds the eight methods that depend on where the page lives: `load_image`, `import_css`, `get_viewport`,
  `set_caption`, `set_base_url`, `on_anchor_click`, `on_mouse_event` and `set_cursor`.
- `yurba::html::render::font_context` holds the fonts every container shares; its loader reads web font files.
- `yurba::display::draw::window_surface` (YurbaDisplay) keeps the page's picture in a frame bitmap and shows it through the window's swap chain.
- `yurba::html::render::draw_context` wraps the drawing context; its address is the `hdc` the engine passes to the container.
  The process here is DPI-unaware, so one CSS pixel is one device pixel (scale 1).

Next: [Building](02-building.md), then the [API](03-api.md).
