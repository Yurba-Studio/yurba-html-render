#include "geometry.h"
#include <algorithm>
#include <cmath>

namespace yurba::html::render
{
	draw_context* ctx_of(html::uint_ptr hdc)
	{
		return reinterpret_cast<draw_context*>(hdc);
	}

	draw_context* painted_ctx_of(html::uint_ptr hdc)
	{
		draw_context* ctx = ctx_of(hdc);
		return ctx && !ctx->skip_until ? ctx : nullptr;
	}

	draw::rect intersect(const draw::rect& a, const draw::rect& b)
	{
		return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
	}

	bool empty(const draw::rect& r)
	{
		return !(r.right > r.left && r.bottom > r.top);
	}

	draw::rect expanded(const draw::rect& r, float margin)
	{
		return {r.left - margin, r.top - margin, r.right + margin, r.bottom + margin};
	}

	draw::rect snapped(const draw::rect& r)
	{
		return {std::floor(r.left + 0.5f), std::floor(r.top + 0.5f), std::floor(r.right + 0.5f), std::floor(r.bottom + 0.5f)};
	}

	draw::rect visible_area(const draw_context& ctx)
	{
		draw::matrix inv = ctx.world;
		if(!inv.invert()) return {-1e9f, -1e9f, 1e9f, 1e9f};

		return inv.bounds(ctx.paint_clip);
	}

	draw::rect device_area(const draw_context& ctx, const html::position* bounds, float margin)
	{
		draw::rect area = expanded(ctx.paint_clip, margin);
		if(bounds) area = intersect(expanded(ctx.world.bounds(render::rect(*bounds)), margin), area);

		return {std::floor(area.left), std::floor(area.top), std::ceil(area.right), std::ceil(area.bottom)};
	}

	bool has_radius(const html::border_radiuses& r)
	{
		auto pos = [](html::pixel_t v)
		{
			return (float) v > 0;
		};

		return (pos(r.top_left_x) && pos(r.top_left_y)) || (pos(r.top_right_x) && pos(r.top_right_y)) ||
		       (pos(r.bottom_right_x) && pos(r.bottom_right_y)) || (pos(r.bottom_left_x) && pos(r.bottom_left_y));
	}

	bool corners_hidden(const html::position& box, const html::border_radiuses& radius, const draw::rect& visible)
	{
		const draw::rect b = render::rect(box);

		// unreduced radii plus a pixel for antialiasing
		auto reached = [&](html::pixel_t rx, html::pixel_t ry, float x0, float y0, float sx, float sy)
		{
			const float w = (float) rx;
			const float h = (float) ry;
			if(w <= 0 || h <= 0) return false;

			const float x1 = x0 + sx * (w + 1);
			const float y1 = y0 + sy * (h + 1);

			return visible.left < std::max(x0, x1) && visible.right > std::min(x0, x1) && visible.top < std::max(y0, y1) &&
			       visible.bottom > std::min(y0, y1);
		};

		return !reached(radius.top_left_x, radius.top_left_y, b.left, b.top, 1, 1) &&
		       !reached(radius.top_right_x, radius.top_right_y, b.right, b.top, -1, 1) &&
		       !reached(radius.bottom_right_x, radius.bottom_right_y, b.right, b.bottom, -1, -1) &&
		       !reached(radius.bottom_left_x, radius.bottom_left_y, b.left, b.bottom, 1, -1);
	}

	draw::rounded_box rounded_box(const html::position& pos, const html::border_radiuses& radius)
	{
		const draw::rect box = render::rect(pos);

		auto corner = [](html::pixel_t x, html::pixel_t y)
		{
			return (float) x > 0 && (float) y > 0 ? draw::size{(float) x, (float) y} : draw::size{0, 0};
		};

		draw::size tl = corner(radius.top_left_x, radius.top_left_y);
		draw::size tr = corner(radius.top_right_x, radius.top_right_y);
		draw::size br = corner(radius.bottom_right_x, radius.bottom_right_y);
		draw::size bl = corner(radius.bottom_left_x, radius.bottom_left_y);

		// css-backgrounds-3 §5.5 corner overlap
		float k = 1;
		auto limit = [&](float sum, float side)
		{
			if(sum > side && sum > 0) k = std::min(k, side / sum);
		};

		limit(tl.width + tr.width, box.width());
		limit(bl.width + br.width, box.width());
		limit(tl.height + bl.height, box.height());
		limit(tr.height + br.height, box.height());

		for(draw::size* s : {&tl, &tr, &br, &bl})
		{
			s->width *= k;
			s->height *= k;
		}

		return {box, {tl, tr, br, bl}};
	}

	draw::path rounded_rect(const html::position& pos, const html::border_radiuses& radius)
	{
		return draw::path::from_rounded_box(rounded_box(pos, radius));
	}
} // namespace yurba::html::render
