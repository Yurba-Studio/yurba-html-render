#pragma once
#include <yurba/html/render/tiles.h>
#include <functional>

namespace yurba::html::render
{
	// Draws area (tile px) of a tile over a copy of old (null: nothing there). False: the device was lost.
	bool paint_tile(draw::context& dc, const draw::bitmap_ptr& bmp, draw::bitmap* old, const RECT& area, double scale,
	                const draw::color& clear, const std::function<void(draw_context&)>& paint);
} // namespace yurba::html::render
