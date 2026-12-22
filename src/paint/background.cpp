#include "background.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

namespace yurba::html::render
{
	namespace
	{
		// more tiles than this are drawn as one pattern
		constexpr int64_t k_max_single_tiles = 64;

		// snapped to device pixels so neighboring boxes meet without a seam
		void fill_snapped(draw_context& ctx, const draw::rect& r, const draw::paint& brush)
		{
			draw::context& dc = ctx.dc();
			const draw::matrix m = ctx.target_matrix(ctx.world);
			if(!m.axis_aligned())
			{
				dc.set_transform(m);
				dc.fill_rect(r, brush);
				return;
			}

			const draw::rect d = snapped(m.bounds(r));
			if(empty(d)) return;

			dc.set_transform({});
			dc.fill_rect(d, brush);
			dc.set_transform(m);
		}

		// lets text over it use ClearType on a transparent root
		void note_opaque_fill(draw_context& ctx, const draw::rect& r)
		{
			const draw::matrix m = ctx.target_matrix(ctx.world);
			if(ctx.opaque() || ctx.targets.size() != 1 || !ctx.pushed.empty() || !m.axis_aligned() || ctx.opaque_fills.size() >= 64) return;

			draw::rect d = intersect(m.bounds(r), ctx.paint_clip);
			d.left = std::ceil(d.left);
			d.top = std::ceil(d.top);
			d.right = std::floor(d.right);
			d.bottom = std::floor(d.bottom);
			if(!empty(d)) ctx.opaque_fills.push_back(d);
		}

		// The repeated box of a background layer: where its first tile starts, and which of the tiles are visible.
		struct tile_grid
		{
				float start_x = 0;
				float start_y = 0;
				float w = 0;
				float h = 0;
				int first_x = 0;
				int last_x = 1;
				int first_y = 0;
				int last_y = 1;

				int64_t count() const { return int64_t(last_x - first_x) * (last_y - first_y); }

				draw::rect tile(int x, int y) const
				{
					return {start_x + x * w, start_y + y * h, start_x + (x + 1) * w, start_y + (y + 1) * h};
				}

				draw::rect visible() const
				{
					return {start_x + first_x * w, start_y + first_y * h, start_x + last_x * w, start_y + last_y * h};
				}
		};

		// one axis: moves start back to the first tile that reaches into lo..hi; returns how many tiles cover it
		int repeat_over(float& start, float size, float lo, float hi)
		{
			// in double, clamped: a tiny tile over a huge clip box would overflow int
			auto tiles = [](double n)
			{
				return n > 0 ? int(std::min(std::ceil(n), 1e8)) : 0;
			};

			const int before = start > lo ? tiles((double(start) - lo) / size) : 0;
			const int after = start + size < hi ? tiles((double(hi) - start - size) / size) : 0;
			start -= float(double(before) * size);
			return 1 + before + after;
		}

		// the tiles of one axis that reach into lo..hi, and one more on each side
		void limit_to(float lo, float hi, float start, float size, int& first, int& last)
		{
			auto index = [](double n)
			{
				return int(std::clamp(n, -1e9, 1e9));
			};

			const int count = last;
			first = std::clamp(index(std::floor((double(lo) - start) / size)) - 1, 0, count);
			last = std::clamp(index(std::ceil((double(hi) - start) / size)) + 1, first, count);
		}

		tile_grid make_tiles(const html::background_layer& layer, const draw::rect& visible)
		{
			const draw::rect clip = render::rect(layer.clip_box);
			const bool all = layer.repeat == html::background_repeat_repeat;

			tile_grid g;
			g.w = (float) layer.origin_box.width;
			g.h = (float) layer.origin_box.height;
			g.start_x = (float) layer.origin_box.x;
			g.start_y = (float) layer.origin_box.y;

			if(g.w > 0 && (all || layer.repeat == html::background_repeat_repeat_x))
			{
				g.last_x = repeat_over(g.start_x, g.w, clip.left, clip.right);
			}
			if(g.h > 0 && (all || layer.repeat == html::background_repeat_repeat_y))
			{
				g.last_y = repeat_over(g.start_y, g.h, clip.top, clip.bottom);
			}

			if(g.last_x > 1 || g.last_y > 1)
			{
				if(g.w > 0) limit_to(visible.left, visible.right, g.start_x, g.w, g.first_x, g.last_x);
				if(g.h > 0) limit_to(visible.top, visible.bottom, g.start_y, g.h, g.first_y, g.last_y);
			}

			return g;
		}

		// Paints one tile within area: the tile itself, or the part of it inside a plain (unrounded) layer box, which then
		// has no clip of its own. With a shape, it fills that instead.
		using tile_painter =
			std::function<void(draw::context& dc, const draw::path* shape, const draw::rect& tile, const draw::rect& area)>;

		// the tile drawn once into a bitmap, and that repeated
		void fill_pattern(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer, const tile_grid& g, bool plain,
		                  const tile_painter& draw_tile)
		{
			draw::context& dc = ctx.dc();
			const float sx = static_cast<float>(std::hypot(ctx.world.m11, ctx.world.m12));
			const float sy = static_cast<float>(std::hypot(ctx.world.m21, ctx.world.m22));
			// a larger tile is drawn smaller and stretched
			const UINT w = static_cast<UINT>(std::lround(std::clamp(g.w * sx, 1.0f, 4096.0f)));
			const UINT h = static_cast<UINT>(std::lround(std::clamp(g.h * sy, 1.0f, 4096.0f)));

			draw::bitmap_options options;
			options.target = true;
			draw::bitmap_ptr bitmap = dc.create_bitmap(w, h, options);
			if(!bitmap) return;

			const draw::rect whole = {0, 0, g.w, g.h};
			ctx.pop_clips(0);
			dc.set_target(bitmap.get());
			dc.set_transform({});
			dc.clear({0, 0, 0, 0});
			dc.set_transform(draw::matrix::scale(w / g.w, h / g.h));
			draw_tile(dc, nullptr, whole, whole);
			dc.set_target(ctx.current().bitmap.get());

			draw::paint brush;
			brush.kind = draw::paint::pattern;
			brush.pattern_bitmap = bitmap;
			brush.extend_x = draw::extend::wrap;
			brush.extend_y = draw::extend::wrap;
			brush.transform = draw::matrix::scale(g.w / w, g.h / h) * draw::matrix::translation(g.start_x, g.start_y);

			clips.sync(ctx);

			const draw::rect clip = render::rect(layer.clip_box);
			const bool as_layer = !plain && push_layer_clip(ctx, layer);
			dc.set_transform(ctx.target_matrix(ctx.world));
			dc.fill_rect(intersect(g.visible(), plain ? intersect(render::rect(layer.border_box), clip) : clip), brush);
			if(!plain) pop_rect_clip(ctx, as_layer);
			ctx.apply_world();
		}

		// shape_ok: draw_tile can fill the rounded box instead of the tile
		void fill_tiles(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer, bool shape_ok,
		                const tile_painter& draw_tile)
		{
			draw::context& dc = ctx.dc();
			const draw::rect clip = render::rect(layer.clip_box);
			const draw::rect box = intersect(render::rect(layer.border_box), clip);
			const draw::rect visible = intersect(visible_area(ctx), clip);

			const tile_grid g = make_tiles(layer, visible);
			if(g.w <= 0 || g.h <= 0 || g.count() <= 0) return;

			// A plain box needs no clip: the fill is cut to it. An antialiased clip over the antialiased fill multiplies the
			// coverage of an edge between pixels (a 1px gradient line at y+0.5 came out a quarter strong on each of its two
			// rows, where a solid one, an animated layer and Chrome give half), and it costs a clip push per layer.
			const bool plain =
				!render::has_radius(layer.border_radius) || render::corners_hidden(layer.border_box, layer.border_radius, visible);

			// a rounded-box layer clip costs much more than filling the shape
			if(shape_ok && !plain && g.count() == 1)
			{
				const draw::rect tile = g.tile(g.first_x, g.first_y);
				const draw::path shape = render::rounded_rect(layer.border_box, layer.border_radius);

				clips.sync(ctx);
				const bool as_layer = push_rect_clip(ctx, intersect(tile, clip));
				draw_tile(dc, &shape, tile, tile);
				pop_rect_clip(ctx, as_layer);
				ctx.apply_world();
				return;
			}

			if(g.count() > k_max_single_tiles)
			{
				fill_pattern(ctx, clips, layer, g, plain, draw_tile);
				return;
			}

			clips.sync(ctx);
			const bool as_layer = !plain && push_layer_clip(ctx, layer);
			for(int x = g.first_x; x < g.last_x; x++)
			{
				for(int y = g.first_y; y < g.last_y; y++)
				{
					const draw::rect tile = g.tile(x, y);
					const draw::rect area = plain ? intersect(tile, box) : tile;
					if(empty(area)) continue;

					dc.set_transform(ctx.target_matrix(ctx.world));
					draw_tile(dc, nullptr, tile, area);
				}
			}
			if(!plain) pop_rect_clip(ctx, as_layer);
			ctx.apply_world();
		}

		std::vector<draw::gradient_stop> gradient_stops(const std::vector<html::background_layer::color_point>& points)
		{
			std::vector<draw::gradient_stop> stops;
			for(const auto& p : points)
			{
				stops.push_back({p.offset, render::color(p.color)});
			}
			return stops;
		}

		// the brush is in the tile's coordinates
		void fill_gradient(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer, draw::paint& brush)
		{
			fill_tiles(ctx, clips, layer, true,
			           [&](draw::context& dc, const draw::path* shape, const draw::rect& tile, const draw::rect& area)
			           {
						   brush.transform = draw::matrix::translation(tile.left, tile.top);
						   if(shape)
							   dc.fill_path(*shape, brush);
						   else
							   dc.fill_rect(area, brush);
					   });
		}

		draw::color mix(const html::web_color& a, const html::web_color& b, float t)
		{
			return {(a.red + (b.red - a.red) * t) / 255.0f, (a.green + (b.green - a.green) * t) / 255.0f,
			        (a.blue + (b.blue - a.blue) * t) / 255.0f, (a.alpha + (b.alpha - a.alpha) * t) / 255.0f};
		}

		// a sector of the circle around 0, 0, at most a quarter: its arc is one bezier
		draw::coons_patch sector_patch(double radius, double from, double to, const draw::color& from_color, const draw::color& to_color)
		{
			auto point = [](double x, double y)
			{
				return draw::point{static_cast<float>(x), static_cast<float>(y)};
			};
			auto between = [](draw::point a, draw::point b, float t)
			{
				return draw::point{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
			};

			const double h = 4.0 / 3.0 * std::tan((to - from) / 4.0);
			const draw::point c = point(0, 0);
			const draw::point p0 = point(radius * std::cos(from), radius * std::sin(from));
			const draw::point p3 = point(radius * std::cos(to), radius * std::sin(to));
			const draw::point p1 = point(p0.x - h * p0.y, p0.y + h * p0.x);
			const draw::point p2 = point(p3.x + h * p3.y, p3.y - h * p3.x);
			const draw::point points[12] = {c,  between(c, p0, 1.0f / 3), between(c, p0, 2.0f / 3), p0, p1, p2,
			                                p3, between(p3, c, 1.0f / 3), between(p3, c, 2.0f / 3), c,  c,  c};

			draw::coons_patch patch;
			std::copy(std::begin(points), std::end(points), patch.p);
			patch.corner[0] = from_color;
			patch.corner[1] = from_color;
			patch.corner[2] = to_color;
			patch.corner[3] = to_color;
			patch.antialiased[1] = false;
			patch.antialiased[2] = false;
			patch.antialiased[3] = false;
			return patch;
		}

		// a mesh of circle sectors
		std::vector<draw::coons_patch> conic_patches(const html::background_layer::conic_gradient& gradient)
		{
			constexpr double pi = std::numbers::pi;

			auto points = gradient.color_points;
			if(points.size() == 2)
			{
				const html::web_color a = points[0].color;
				const html::web_color b = points[1].color;
				html::background_layer::color_point mid;
				mid.offset = (points[0].offset + points[1].offset) / 2;
				mid.color.red = static_cast<html::byte>((a.red + b.red) / 2);
				mid.color.green = static_cast<html::byte>((a.green + b.green) / 2);
				mid.color.blue = static_cast<html::byte>((a.blue + b.blue) / 2);
				mid.color.alpha = static_cast<html::byte>((a.alpha + b.alpha) / 2);
				points.insert(points.begin() + 1, mid);
			}

			const double angle = gradient.angle * pi / 180.0 - pi / 2.0;
			const double radius = std::max(1.0f, gradient.radius);

			std::vector<draw::coons_patch> patches;
			for(size_t i = 0; i + 1 < points.size(); i++)
			{
				// only the one turn that shows: a stop can be millions of turns away
				const double first = points[i].offset;
				const double last = points[i + 1].offset;
				const double start = std::max(first, 0.0);
				const double end = std::min(last, 1.0);
				if(!(end > start)) continue;

				const double a = start * 2 * pi + angle;
				const double b = end * 2 * pi + angle;
				const double t0 = (start - first) / (last - first);
				const double t1 = (end - first) / (last - first);

				const int pieces = std::max(1, static_cast<int>(std::ceil((b - a) / (pi / 2))));
				for(int k = 0; k < pieces; k++)
				{
					const draw::color from = mix(points[i].color, points[i + 1].color, static_cast<float>(t0 + (t1 - t0) * k / pieces));
					const draw::color to = mix(points[i].color, points[i + 1].color, static_cast<float>(t0 + (t1 - t0) * (k + 1) / pieces));
					patches.push_back(sector_patch(radius, a + (b - a) * k / pieces, a + (b - a) * (k + 1) / pieces, from, to));
				}
			}
			return patches;
		}
	} // namespace

	void paint_solid_fill(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer, const html::web_color& color)
	{
		if(color == html::web_color::transparent || color.alpha == 0) return;

		clips.sync(ctx);

		const draw::paint brush = draw::paint::of(render::color(color));
		const draw::rect clip = render::rect(layer.clip_box);
		const draw::rect r = intersect(render::rect(layer.border_box), clip);

		if(!render::has_radius(layer.border_radius))
		{
			if(!empty(r))
			{
				fill_snapped(ctx, r, brush);
				if(color.alpha == 255) note_opaque_fill(ctx, r);
			}
		}
		else if(render::corners_hidden(layer.border_box, layer.border_radius, intersect(visible_area(ctx), clip)))
		{
			// not snapped: must match the rounded geometry's edges
			if(!empty(r)) ctx.dc().fill_rect(r, brush);
		}
		else
		{
			const bool as_layer = push_rect_clip(ctx, clip);
			ctx.dc().fill_path(render::rounded_rect(layer.border_box, layer.border_radius), brush);
			pop_rect_clip(ctx, as_layer);
		}

		ctx.apply_world();
	}

	void paint_rect(draw_context& ctx, const clip_stack& clips, const html::position& pos, const html::web_color& color)
	{
		if(color.alpha == 0) return;

		clips.sync(ctx);
		fill_snapped(ctx, render::rect(pos), draw::paint::of(render::color(color)));
		ctx.apply_world();
	}

	void paint_linear_gradient(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer,
	                           const html::background_layer::linear_gradient& gradient)
	{
		if(gradient.color_points.empty()) return;

		const float x = (float) layer.origin_box.x;
		const float y = (float) layer.origin_box.y;

		draw::paint brush;
		brush.kind = draw::paint::linear;
		brush.stops = gradient_stops(gradient.color_points);
		brush.start = {gradient.start.x - x, gradient.start.y - y};
		brush.end = {gradient.end.x - x, gradient.end.y - y};
		fill_gradient(ctx, clips, layer, brush);
	}

	void paint_radial_gradient(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer,
	                           const html::background_layer::radial_gradient& gradient)
	{
		if(gradient.color_points.empty()) return;

		draw::paint brush;
		brush.kind = draw::paint::radial;
		brush.stops = gradient_stops(gradient.color_points);
		brush.center = {gradient.position.x - (float) layer.origin_box.x, gradient.position.y - (float) layer.origin_box.y};
		brush.rx = gradient.radius.x;
		brush.ry = gradient.radius.y;
		fill_gradient(ctx, clips, layer, brush);
	}

	void paint_conic_gradient(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer,
	                          const html::background_layer::conic_gradient& gradient)
	{
		const std::vector<draw::coons_patch> patches = conic_patches(gradient);
		if(patches.empty()) return;

		const draw::point center = {gradient.position.x - (float) layer.origin_box.x, gradient.position.y - (float) layer.origin_box.y};
		fill_tiles(ctx, clips, layer, false,
		           [&](draw::context& dc, const draw::path*, const draw::rect& tile, const draw::rect& area)
		           {
					   const draw::matrix saved = dc.transform();
					   dc.push_clip(area, true);
					   dc.set_transform(draw::matrix::translation(tile.left + center.x, tile.top + center.y) * saved);
					   dc.draw_gradient_mesh(patches);
					   dc.set_transform(saved);
					   dc.pop_clip();
				   });
	}

	void paint_list_marker(draw_context& ctx, const clip_stack& clips, const html::list_marker& marker)
	{
		const float w = (float) marker.pos.width;
		const float h = (float) marker.pos.height;
		if(w <= 0 || h <= 0) return;

		clips.sync(ctx);

		const draw::paint brush = draw::paint::of(render::color(marker.color));
		const draw::point center = {(float) marker.pos.x + w / 2, (float) marker.pos.y + h / 2};

		switch(marker.marker_type)
		{
		case html::list_style_type_circle:
			ctx.dc().stroke_ellipse(center, w / 2 - 0.5f, h / 2 - 0.5f, brush, 1.0f);
			break;
		case html::list_style_type_disc:
			ctx.dc().fill_ellipse(center, w / 2, h / 2, brush);
			break;
		case html::list_style_type_square:
			ctx.dc().fill_rect(render::rect(marker.pos), brush);
			break;
		default:
			break;
		}
	}
} // namespace yurba::html::render
