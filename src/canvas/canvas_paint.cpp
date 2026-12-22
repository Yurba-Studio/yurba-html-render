#include "canvas.h"
#include "canvas_set.h"
#include <yurba/html/render/image.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace yurba::html::render
{
	namespace
	{
		constexpr int k_conic_colors = 1024;
	}

	void canvas::set_color(paint& p, const std::string& text)
	{
		html::web_color color;
		if(!parse_color(m_owner, text, color)) return;

		p = paint();
		p.color = color;
	}

	void canvas::set_gradient(paint& p, const html::canvas_call& call)
	{
		p = paint();
		p.gradient = true;
		p.gradient_id = static_cast<html::uint_ptr>(call.num[0]);
	}

	void canvas::create_gradient(const html::canvas_call& call)
	{
		const double* n = call.num;
		gradient g;

		if(call.op == html::canvas_op_create_radial)
		{
			g.kind = gradient::radial;
			g.x0 = n[1];
			g.y0 = n[2];
			g.r0 = n[3];
			g.x1 = n[4];
			g.y1 = n[5];
			g.r1 = n[6];
		}
		else if(call.op == html::canvas_op_create_conic)
		{
			g.kind = gradient::conic;
			g.angle = n[1];
			g.x0 = n[2];
			g.y0 = n[3];
		}
		else
		{
			g.x0 = n[1];
			g.y0 = n[2];
			g.x1 = n[3];
			g.y1 = n[4];
		}

		m_gradients[static_cast<html::uint_ptr>(n[0])] = g;
	}

	void canvas::add_stop(const html::canvas_call& call)
	{
		auto g = m_gradients.find(static_cast<html::uint_ptr>(call.num[0]));
		gradient_stop stop;
		if(g == m_gradients.end() || !parse_color(m_owner, call.text, stop.color)) return;

		stop.offset = call.num[1];
		auto& stops = g->second.stops;
		auto after = std::upper_bound(stops.begin(), stops.end(), stop, [](const auto& a, const auto& b) { return a.offset < b.offset; });
		stops.insert(after, stop);
		g->second.version++;
	}

	void canvas::create_pattern(const html::canvas_call& call)
	{
		// repeat, repeat-x, repeat-y, no-repeat
		const int repetition = std::clamp(static_cast<int>(call.num[1]), 0, 3);
		pattern p;
		p.repeat_x = repetition == 0 || repetition == 1;
		p.repeat_y = repetition == 0 || repetition == 2;
		p.url = call.text;
		if(p.url.empty() && call.count > 2) p.source = static_cast<html::uint_ptr>(call.num[2]);

		m_patterns[static_cast<html::uint_ptr>(call.num[0])] = p;
	}

	void canvas::set_pattern_transform(const html::canvas_call& call)
	{
		auto p = m_patterns.find(static_cast<html::uint_ptr>(call.num[0]));
		if(p != m_patterns.end() && call.count >= 7) p->second.transform = numbers_matrix(call.num + 1);
	}

	bool canvas::is_conic(const paint& p) const
	{
		if(!p.gradient) return false;

		auto g = m_gradients.find(p.gradient_id);
		return g != m_gradients.end() && g->second.kind == gradient::conic;
	}

	html::web_color canvas::solid_color(const paint& p) const
	{
		if(!p.gradient) return p.color;

		auto g = m_gradients.find(p.gradient_id);
		if(g != m_gradients.end() && !g->second.stops.empty()) return g->second.stops.front().color;
		return html::web_color(0, 0, 0, 255);
	}

	draw::paint canvas::brush_of(const paint& p, const draw::rect* area)
	{
		if(!p.gradient) return draw::paint::of(render::color(p.color, static_cast<float>(m_state.alpha)));

		draw::paint ret;
		auto pattern = m_patterns.find(p.gradient_id);
		if(pattern != m_patterns.end() && pattern_brush(pattern->second, ret)) return ret;

		auto gradient = m_gradients.find(p.gradient_id);
		if(gradient != m_gradients.end() && !gradient->second.stops.empty()) return gradient_brush(gradient->second, area);
		return draw::paint::of({0, 0, 0, 0});
	}

	draw::paint canvas::gradient_brush(gradient& g, const draw::rect* area)
	{
		draw::paint ret;
		if(g.kind == gradient::conic)
		{
			draw::matrix inverse;
			draw::bitmap_ptr image = conic_image(g, area);
			if(!image || !invert(m_state.transform, inverse)) return draw::paint::of({0, 0, 0, 0});

			ret.kind = draw::paint::pattern;
			ret.pattern_bitmap = image;
			ret.filter = draw::interpolation::nearest;
			ret.transform = draw::matrix::translation(static_cast<float>(g.image_at.x), static_cast<float>(g.image_at.y)) * inverse;
			return ret;
		}

		// a radial brush goes from a point to the larger circle: the smaller one is at inner
		const bool radial = g.kind == gradient::radial;
		const bool shrinks = radial && g.r0 > g.r1;
		const double large = std::max(g.r0, g.r1);
		const double inner = radial && large > 0 ? std::clamp(std::min(g.r0, g.r1) / large, 0.0, 1.0) : 0.0;

		for(const auto& s : g.stops)
		{
			const double offset = inner + (shrinks ? 1 - s.offset : s.offset) * (1 - inner);
			ret.stops.push_back({static_cast<float>(offset), render::color(s.color, static_cast<float>(m_state.alpha))});
		}
		if(shrinks) std::reverse(ret.stops.begin(), ret.stops.end());

		if(radial)
		{
			// from the larger circle's center to the smaller one's, and on to where the radius is 0; the brush can't do circles
			// that aren't inside each other, their rings are only close
			const bool nested = std::hypot(g.x0 - g.x1, g.y0 - g.y1) < std::abs(g.r1 - g.r0);
			double reach = nested ? 1 / (1 - inner) : 1;
			if(shrinks) reach = -reach;

			ret.kind = draw::paint::radial;
			ret.center = {static_cast<float>(shrinks ? g.x0 : g.x1), static_cast<float>(shrinks ? g.y0 : g.y1)};
			ret.origin_offset = {static_cast<float>((g.x0 - g.x1) * reach), static_cast<float>((g.y0 - g.y1) * reach)};
			ret.rx = static_cast<float>(large);
			ret.ry = static_cast<float>(large);
		}
		else
		{
			ret.kind = draw::paint::linear;
			ret.start = {static_cast<float>(g.x0), static_cast<float>(g.y0)};
			ret.end = {static_cast<float>(g.x1), static_cast<float>(g.y1)};
		}
		return ret;
	}

	// count premultiplied BGRA colors from offset 0 to 1, interpolated unpremultiplied
	std::vector<uint32_t> canvas::gradient_colors(const std::vector<gradient_stop>& stops, double alpha, int count)
	{
		auto byte = [](double v)
		{
			return static_cast<uint32_t>(std::clamp(std::lround(v), 0L, 255L));
		};

		std::vector<uint32_t> ret(count);
		size_t k = 0;
		for(int i = 0; i < count; i++)
		{
			const double t = static_cast<double>(i) / (count - 1);
			while(k + 1 < stops.size() && stops[k + 1].offset <= t)
			{
				k++;
			}

			const gradient_stop& a = stops[k];
			const gradient_stop& b = k + 1 < stops.size() ? stops[k + 1] : a;
			double part = 0;
			if(t > a.offset && b.offset > a.offset) part = std::clamp((t - a.offset) / (b.offset - a.offset), 0.0, 1.0);

			auto mix = [&](double x, double y)
			{
				return x + (y - x) * part;
			};

			const double al = mix(a.color.alpha, b.color.alpha) / 255.0 * alpha;
			const double red = mix(a.color.red, b.color.red);
			const double green = mix(a.color.green, b.color.green);
			const double blue = mix(a.color.blue, b.color.blue);

			ret[i] = (byte(al * 255) << 24) | (byte(red * al) << 16) | (byte(green * al) << 8) | byte(blue * al);
		}
		return ret;
	}

	// one color per bitmap pixel of area, the first at g.image_at
	draw::bitmap_ptr canvas::conic_image(gradient& g, const draw::rect* area)
	{
		const float alpha = static_cast<float>(m_state.alpha);
		int x0 = 0;
		int y0 = 0;
		int x1 = m_width;
		int y1 = m_height;
		if(area)
		{
			x0 = std::clamp(static_cast<int>(std::floor(area->left)) - 1, 0, m_width);
			y0 = std::clamp(static_cast<int>(std::floor(area->top)) - 1, 0, m_height);
			x1 = std::clamp(static_cast<int>(std::ceil(area->right)) + 1, 0, m_width);
			y1 = std::clamp(static_cast<int>(std::ceil(area->bottom)) + 1, 0, m_height);
		}
		if(x1 <= x0 || y1 <= y0) return nullptr;

		const bool same = g.image && g.image_generation == m_generation && g.image_version == g.version && g.image_alpha == alpha &&
		                  memcmp(&g.image_transform, &m_state.transform, sizeof(draw::matrix)) == 0;
		if(same && g.image_at.x <= x0 && g.image_at.y <= y0 && g.image_at.x + static_cast<int>(g.image->width()) >= x1 &&
		   g.image_at.y + static_cast<int>(g.image->height()) >= y1)
		{
			return g.image;
		}

		g.image.reset();
		draw::matrix inverse;
		if(!invert(m_state.transform, inverse)) return nullptr;

		const std::vector<uint32_t> colors = gradient_colors(g.stops, alpha, k_conic_colors);

		const int w = x1 - x0;
		const int h = y1 - y0;
		std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
		for(int y = 0; y < h; y++)
		{
			for(int x = 0; x < w; x++)
			{
				const double dx = x0 + x + 0.5;
				const double dy = y0 + y + 0.5;
				const double ux = dx * inverse.m11 + dy * inverse.m21 + inverse.dx - g.x0;
				const double uy = dx * inverse.m12 + dy * inverse.m22 + inverse.dy - g.y0;
				double t = (std::atan2(uy, ux) - g.angle) / (2 * std::numbers::pi);
				t -= std::floor(t);
				// NaN from an overflowed transform
				if(!(t >= 0)) t = 0;
				pixels[static_cast<size_t>(y) * w + x] = colors[std::min(k_conic_colors - 1, static_cast<int>(t * k_conic_colors))];
			}
		}

		g.image = m_dc->create_bitmap(w, h, {}, pixels.data(), w * 4);
		if(!g.image) return nullptr;

		g.image_generation = m_generation;
		g.image_version = g.version;
		g.image_alpha = alpha;
		g.image_transform = m_state.transform;
		g.image_at = {x0, y0};
		return g.image;
	}

	bool canvas::pattern_brush(pattern& p, draw::paint& out)
	{
		source_image source;
		if(!p.url.empty())
		{
			render::image_ptr image = m_owner.get_image(p.url);
			if(!image) return false;

			source.bitmap = image->bitmap(*m_dc);
			source.width = image->width();
			source.height = image->height();
		}
		else
		{
			canvas* other = m_others.find(p.source);
			if(!other || other == this) return false;

			source.bitmap = other->finished_bitmap();
			source.width = other->m_width;
			source.height = other->m_height;
		}
		if(!source.bitmap || source.width <= 0 || source.height <= 0) return false;

		const uint32_t px_width = source.bitmap->width();
		const uint32_t px_height = source.bitmap->height();

		// the brush clamps to edge pixels, so sides that don't repeat get a transparent border
		UINT pad_x = p.repeat_x ? 0 : 1;
		UINT pad_y = p.repeat_y ? 0 : 1;
		draw::bitmap_ptr bitmap = source.bitmap;
		if(pad_x || pad_y)
		{
			if(draw::bitmap_ptr padded = padded_bitmap(p, source.bitmap, pad_x, pad_y))
			{
				bitmap = padded;
			}
			else
			{
				pad_x = 0;
				pad_y = 0;
			}
		}

		out = draw::paint();
		out.kind = draw::paint::pattern;
		out.pattern_bitmap = bitmap;
		out.extend_x = p.repeat_x ? draw::extend::wrap : draw::extend::clamp;
		out.extend_y = p.repeat_y ? draw::extend::wrap : draw::extend::clamp;
		out.filter = m_state.smoothing ? draw::interpolation::linear : draw::interpolation::nearest;
		out.opacity = static_cast<float>(m_state.alpha);
		out.transform = draw::matrix::translation(-static_cast<float>(pad_x), -static_cast<float>(pad_y)) *
		                draw::matrix::scale(static_cast<float>(source.width / px_width), static_cast<float>(source.height / px_height)) *
		                p.transform;
		return true;
	}

	draw::bitmap_ptr canvas::padded_bitmap(pattern& p, const draw::bitmap_ptr& source, UINT pad_x, UINT pad_y)
	{
		// a canvas draws into the same bitmap, so its copy is made each time
		if(p.padded && p.padded_of == source && !p.url.empty()) return p.padded;

		const UINT w = source->width() + 2 * pad_x;
		const UINT h = source->height() + 2 * pad_y;
		const std::vector<uint32_t> zero(static_cast<size_t>(w) * h, 0);
		const draw::point at = {static_cast<float>(pad_x), static_cast<float>(pad_y)};

		p.padded = m_dc->create_bitmap(w, h, {}, zero.data(), w * 4);
		if(p.padded && !p.padded->copy_from(&at, *source, nullptr)) p.padded.reset();
		p.padded_of = source;
		return p.padded;
	}

	draw::stroke canvas::stroke_style() const
	{
		draw::cap cap = draw::cap::flat;
		if(m_state.cap == 1)
			cap = draw::cap::round;
		else if(m_state.cap == 2)
			cap = draw::cap::square;

		draw::stroke s;
		s.start = cap;
		s.end = cap;
		s.dash_cap = cap;
		s.line_join = draw::join::miter_or_bevel;
		if(m_state.join == 1)
			s.line_join = draw::join::round;
		else if(m_state.join == 2)
			s.line_join = draw::join::bevel;
		s.miter_limit = static_cast<float>(m_state.miter);

		// dashes are in line widths
		const double width = m_state.line_width;
		for(float d : m_state.dash)
		{
			s.dashes.push_back(width > 0 ? static_cast<float>(d / width) : d);
		}
		if(!s.dashes.empty() && width > 0) s.dash_offset = static_cast<float>(m_state.dash_offset / width);
		return s;
	}

	std::optional<draw::path> canvas::user_geometry(const canvas_path& p, draw::fill_rule rule) const
	{
		const auto device = p.geometry(rule);
		draw::matrix inverse;
		if(!device || !invert(m_state.transform, inverse)) return std::nullopt;

		return device->transformed(inverse);
	}

	void canvas::paint_path(const html::canvas_call& call)
	{
		if(!begin()) return;

		const bool fill = call.op == html::canvas_op_fill;
		const paint& p = fill ? m_state.fill : m_state.stroke;
		const draw::matrix& t = m_state.transform;
		const draw::fill_rule rule = fill && call.count > 0 && call.num[0] == 1 ? draw::fill_rule::even_odd : draw::fill_rule::nonzero;

		// transformed geometries are slow; stay in device px when the transform doesn't matter
		const bool device = !p.gradient && (fill || (t.m11 == 1 && t.m12 == 0 && t.m21 == 0 && t.m22 == 1));
		const canvas_path& path = path_for(call);
		const std::optional<draw::path> geometry = device ? path.geometry(rule) : user_geometry(path, rule);
		if(!geometry) return;

		const float line_width = static_cast<float>(m_state.line_width);
		draw::stroke style;
		if(!fill) style = stroke_style();

		draw::rect area;
		const bool conic = is_conic(p);
		if(conic) area = geometry->bounds(device ? draw::matrix() : t, fill ? 0 : line_width, fill ? nullptr : &style);

		const draw::paint brush = brush_of(p, conic ? &area : nullptr);
		draw(
			[&](draw::context& dc)
			{
				if(device) dc.set_transform({});
				if(fill)
					dc.fill_path(*geometry, brush);
				else
					dc.stroke_path(*geometry, brush, line_width, &style);
			});
		m_dc->set_transform(m_state.transform);
	}

	void canvas::paint_rect(const html::canvas_call& call)
	{
		if(!begin()) return;

		auto f = [](double v)
		{
			return static_cast<float>(v);
		};

		const double* n = call.num;
		const auto [left, right] = std::minmax({n[0], n[0] + n[2]});
		const auto [top, bottom] = std::minmax({n[1], n[1] + n[3]});
		const draw::rect r = {f(left), f(top), f(right), f(bottom)};

		if(call.op == html::canvas_op_clear_rect)
		{
			auto erase = [&]
			{
				m_dc->set_transform(m_state.transform);
				m_dc->set_primitive_blend(draw::primitive_blend::copy);
				m_dc->fill_rect(r, draw::paint::of(clear_color()));
				m_dc->set_primitive_blend(draw::primitive_blend::source_over);
			};

			if(shape_clipped())
				draw_apart([&](draw::bitmap&) { erase(); });
			else
				erase();
		}
		else if(call.op == html::canvas_op_fill_rect)
		{
			const draw::rect area = m_state.transform.bounds(r);
			const draw::paint brush = brush_of(m_state.fill, &area);
			draw([&](draw::context& dc) { dc.fill_rect(r, brush); });
		}
		else
		{
			const float reach = f(m_state.line_width * (m_state.miter + 1));
			const draw::rect area = m_state.transform.bounds({r.left - reach, r.top - reach, r.right + reach, r.bottom + reach});
			const draw::paint brush = brush_of(m_state.stroke, &area);
			const draw::stroke style = stroke_style();
			draw([&](draw::context& dc) { dc.stroke_rect(r, brush, f(m_state.line_width), &style); });
		}
	}
} // namespace yurba::html::render
