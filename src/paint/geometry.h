#pragma once
#include <yurba/html/render/draw_context.h>

namespace yurba::html::render
{
	draw_context* ctx_of(html::uint_ptr hdc);
	// null also while painting is skipped (draw_context::skip_until)
	draw_context* painted_ctx_of(html::uint_ptr hdc);

	draw::rect intersect(const draw::rect& a, const draw::rect& b);
	bool empty(const draw::rect& r);
	draw::rect expanded(const draw::rect& r, float margin);
	draw::rect snapped(const draw::rect& r);

	// what is being painted, in the current drawing coordinates
	draw::rect visible_area(const draw_context& ctx);
	// whole device px of bounds (null: everything) within what is being painted, both widened by margin
	draw::rect device_area(const draw_context& ctx, const html::position* bounds, float margin = 0);
} // namespace yurba::html::render
