#include "borders.h"
#include "path_builder.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>

namespace yurba::html::render
{
	using html::operator""_px;

	namespace
	{
		constexpr double pi = std::numbers::pi;

		struct side_widths
		{
				double left = 0;
				double top = 0;
				double right = 0;
				double bottom = 0;
		};

		// One side, drawn as the left one; the transform turns it into place.
		class side_painter
		{
			public:
				enum real_side_t
				{
					left_side,
					top_side,
					right_side,
					bottom_side
				};

				struct corner
				{
						double radius_x = 0;
						double radius_y = 0;
						// of the side it joins
						double width = 0;

						bool rounded() const { return radius_x != 0 && radius_y != 0; }

						// no curve is left at these distances from the outer edges
						bool sharp_at(double x, double y) const { return radius_x <= x || radius_y <= y; }
				};

				real_side_t real_side = left_side;
				html::web_color color;
				html::border_style style = html::border_style_none;
				double width = 0;
				corner top_corner;
				corner bottom_corner;

				side_painter(draw::context& dc, double left, double top, double bottom)
					: m_dc(dc), m_left(left), m_top(top), m_bottom(bottom)
				{
				}

				void draw();

			private:
				draw::context& m_dc;
				double m_left;
				double m_top;
				double m_bottom;

				path_builder outline() const;
				// along the side, at a distance from its outer edge, for a stroke of line_width
				path_builder line(double offset, double top_offset, double bottom_offset, double line_width) const;
				// at part of the width, the same part of the joining sides' widths at the corners
				path_builder line_at(double part) const;
				void stroke(const path_builder& p, const html::web_color& c, double line_width, draw::cap cap = draw::cap::flat,
				            const std::vector<float>& dashes = {}, float offset = 0);

				bool lit() const { return real_side == left_side || real_side == top_side; }

				void light_dark(html::web_color& light, html::web_color& dark) const;
				void draw_solid();
				void draw_dashed();
				void draw_dotted();
				void draw_double();
				void draw_inset_outset(bool inset);
				void draw_groove_ridge(bool groove);
		};

		path_builder side_painter::outline() const
		{
			path_builder p;
			if(top_corner.rounded())
			{
				const double x = m_left + top_corner.radius_x;
				const double y = m_top + top_corner.radius_y;
				const double start = pi;
				const double end = start + pi / 2.0 / (top_corner.width / width + 1.0);

				if(top_corner.sharp_at(width, top_corner.width))
					p.move_to(m_left + width, m_top + top_corner.width);
				else
					p.arc(x, y, top_corner.radius_x - width, top_corner.radius_y - top_corner.width, start, end, false);
				p.arc(x, y, top_corner.radius_x, top_corner.radius_y, end, start, true);
			}
			else
			{
				p.move_to(m_left + width, m_top + top_corner.width);
				p.line_to(m_left, m_top);
			}

			if(bottom_corner.rounded())
			{
				const double x = m_left + bottom_corner.radius_x;
				const double y = m_bottom - bottom_corner.radius_y;
				const double end = pi;
				const double start = end - pi / 2.0 / (bottom_corner.width / width + 1.0);
				p.line_to(m_left, y);
				p.arc(x, y, bottom_corner.radius_x, bottom_corner.radius_y, end, start, true);
				if(bottom_corner.sharp_at(width, bottom_corner.width))
					p.line_to(m_left + width, m_bottom - bottom_corner.width);
				else
					p.arc(x, y, bottom_corner.radius_x - width, bottom_corner.radius_y - bottom_corner.width, start, end, false);
			}
			else
			{
				p.line_to(m_left, m_bottom);
				p.line_to(m_left + width, m_bottom - bottom_corner.width);
			}

			p.close();
			return p;
		}

		path_builder side_painter::line(double offset, double top_offset, double bottom_offset, double line_width) const
		{
			// a curve the stroke is wider than leaves gaps at its inner edge: the line is straight there, the outline rounds it
			const double part = line_width / width / 2;
			auto curved = [&](const corner& c, double corner_offset)
			{
				return c.rounded() && !c.sharp_at(offset + line_width / 2, corner_offset + c.width * part);
			};

			path_builder p;
			if(curved(top_corner, top_offset))
			{
				const double end = pi;
				const double start = end + pi / 2.0 / (top_corner.width / width + 1.0);
				p.arc(m_left + top_corner.radius_x, m_top + top_corner.radius_y, top_corner.radius_x - offset,
				      top_corner.radius_y - top_offset, start, end, true);
			}
			else
			{
				p.move_to(m_left + offset, m_top);
			}

			if(curved(bottom_corner, bottom_offset))
			{
				const double start = pi;
				const double end = start - pi / 2.0 / (bottom_corner.width / width + 1.0);
				p.line_to(m_left + offset, m_bottom - bottom_corner.radius_y);
				p.arc(m_left + bottom_corner.radius_x, m_bottom - bottom_corner.radius_y, bottom_corner.radius_x - offset,
				      bottom_corner.radius_y - bottom_offset, start, end, true);
			}
			else
			{
				p.line_to(m_left + offset, m_bottom);
			}
			return p;
		}

		path_builder side_painter::line_at(double part) const
		{
			return line(width * part, top_corner.width * part, bottom_corner.width * part, width);
		}

		void side_painter::stroke(const path_builder& p, const html::web_color& c, double line_width, draw::cap cap,
		                          const std::vector<float>& dashes, float offset)
		{
			if(p.empty() || line_width <= 0) return;

			draw::stroke s;
			s.start = cap;
			s.end = cap;
			s.dash_cap = cap;
			s.dashes = dashes;
			s.dash_offset = offset;
			m_dc.stroke_path(p.geometry(), draw::paint::of(render::color(c)), static_cast<float>(line_width), &s);
		}

		void side_painter::light_dark(html::web_color& light, html::web_color& dark) const
		{
			light = color;
			dark = color.darken(0.33);
			if(color.red == 0 && color.green == 0 && color.blue == 0)
			{
				dark.red = 0x4C;
				dark.green = 0x4C;
				dark.blue = 0x4C;
				light.red = 0xB2;
				light.green = 0xB2;
				light.blue = 0xB2;
			}
		}

		void side_painter::draw_solid()
		{
			stroke(line_at(0.5), color, width);
		}

		// an odd number of pieces, so both ends are alike
		int odd_pieces(int count)
		{
			count = std::max(count, 2);
			return count % 2 == 0 ? count + 1 : count + 2;
		}

		void side_painter::draw_dashed()
		{
			const double length = std::abs(m_bottom - m_top);
			if(length == 0) return;

			// in line widths
			const float dash = static_cast<float>(length / odd_pieces(static_cast<int>(length / (width * 3))) / width);
			stroke(line_at(0.5), color, width, draw::cap::flat, {dash, dash});
		}

		void side_painter::draw_dotted()
		{
			if(m_bottom == m_top) return;

			const double length = std::abs(m_bottom - m_top);
			const int count = odd_pieces(static_cast<int>(std::nearbyint(length / (width * 2.0))));
			const double space = (length - width) / (count - 1.0);
			stroke(line_at(0.5), color, width, draw::cap::round, {0.0f, static_cast<float>(space / width)}, -0.5f);
		}

		void side_painter::draw_double()
		{
			if(width < 3)
			{
				draw_solid();
				return;
			}

			const double w = width / 3.0;
			const double top = top_corner.width;
			const double bottom = bottom_corner.width;

			stroke(line(w / 2.0, top / 6.0, bottom / 6.0, w), color, w);
			stroke(line(width - w / 2.0, top - top / 6.0, bottom - bottom / 6.0, w), color, w);
		}

		void side_painter::draw_inset_outset(bool inset)
		{
			html::web_color light;
			html::web_color dark;
			light_dark(light, dark);

			stroke(line_at(0.5), lit() == inset ? dark : light, width);
		}

		void side_painter::draw_groove_ridge(bool groove)
		{
			if(width == 1)
			{
				draw_solid();
				return;
			}

			html::web_color light;
			html::web_color dark;
			light_dark(light, dark);

			const double w = width / 2.0;
			const double top = top_corner.width;
			const double bottom = bottom_corner.width;
			const bool dark_outside = lit() == groove;
			stroke(line(w / 2.0, top / 4.0, bottom / 4.0, w), dark_outside ? dark : light, w);
			stroke(line(width - w / 2.0, top - top / 4.0, bottom - bottom / 4.0, w), dark_outside ? light : dark, w);
		}

		void side_painter::draw()
		{
			const path_builder clip = outline();
			if(clip.empty()) return;

			const draw::path mask = clip.geometry();
			draw::layer l;
			l.mask = &mask;
			m_dc.push_layer(l);

			switch(style)
			{
			case html::border_style_dotted:
				draw_dotted();
				break;
			case html::border_style_dashed:
				draw_dashed();
				break;
			case html::border_style_double:
				draw_double();
				break;
			case html::border_style_inset:
				draw_inset_outset(true);
				break;
			case html::border_style_outset:
				draw_inset_outset(false);
				break;
			case html::border_style_groove:
				draw_groove_ridge(true);
				break;
			case html::border_style_ridge:
				draw_groove_ridge(false);
				break;
			default:
				draw_solid();
				break;
			}

			m_dc.pop_layer();
		}

		html::border_radiuses inner_radius(const html::border_radiuses& outer, const side_widths& w)
		{
			auto less = [](html::pixel_t v, double by)
			{
				return html::pixel_t(std::max(0.0f, (float) v - static_cast<float>(by)));
			};

			html::border_radiuses ret = outer;
			ret.top_left_x = less(ret.top_left_x, w.left);
			ret.top_left_y = less(ret.top_left_y, w.top);
			ret.top_right_x = less(ret.top_right_x, w.right);
			ret.top_right_y = less(ret.top_right_y, w.top);
			ret.bottom_right_x = less(ret.bottom_right_x, w.right);
			ret.bottom_right_y = less(ret.bottom_right_y, w.bottom);
			ret.bottom_left_x = less(ret.bottom_left_x, w.left);
			ret.bottom_left_y = less(ret.bottom_left_y, w.bottom);
			return ret;
		}

		// four rectangles of one color, snapped to device pixels and at least one thick
		void fill_straight(draw_context& ctx, const draw::rect& box, const side_widths& w, const draw::paint& brush)
		{
			draw::context& dc = ctx.dc();
			const draw::matrix m = ctx.target_matrix(ctx.world);
			const float left = static_cast<float>(w.left);
			const float top = static_cast<float>(w.top);
			const float right = static_cast<float>(w.right);
			const float bottom = static_cast<float>(w.bottom);

			auto fill = [&](const draw::rect& r)
			{
				if(r.empty()) return;

				if(!m.axis_aligned())
				{
					dc.fill_rect(r, brush);
					return;
				}

				draw::rect d = snapped(m.bounds(r));
				if(d.right <= d.left) d.right = d.left + 1;
				if(d.bottom <= d.top) d.bottom = d.top + 1;

				dc.set_transform({});
				dc.fill_rect(d, brush);
				dc.set_transform(m);
			};

			fill({box.left, box.top, box.right, box.top + top});
			fill({box.left, box.bottom - bottom, box.right, box.bottom});
			fill({box.left, box.top + top, box.left + left, box.bottom - bottom});
			fill({box.right - right, box.top + top, box.right, box.bottom - bottom});
		}

		// a ring of one color
		void fill_rounded(draw_context& ctx, html::position outer, html::border_radiuses radius, side_widths w, const draw::paint& brush)
		{
			// As Chrome's pixel-snapped rounded border: under a plain scale the box goes to whole device pixels and each
			// side's width to whole pixels, as the straight borders. Unsnapped, a 1px border at 125% fell across two pixel
			// rows, lighter than the straight parts of the same outline (Google's notched fields).
			const draw::matrix m = ctx.target_matrix(ctx.world);
			if(m.axis_aligned() && m.m11 > 0 && m.m22 > 0)
			{
				const draw::rect d = snapped(m.bounds(render::rect(outer)));
				outer = html::position(html::pixel_t(d.left), html::pixel_t(d.top), html::pixel_t(d.width()), html::pixel_t(d.height()));

				auto pixels = [](double v, float scale)
				{
					return v > 0 ? std::max(1.0, std::floor(v * scale + 0.5)) : 0.0;
				};
				w.left = pixels(w.left, m.m11);
				w.right = pixels(w.right, m.m11);
				w.top = pixels(w.top, m.m22);
				w.bottom = pixels(w.bottom, m.m22);

				for(html::pixel_t* v : {&radius.top_left_x, &radius.top_right_x, &radius.bottom_right_x, &radius.bottom_left_x})
				{
					*v = html::pixel_t((float) *v * m.m11);
				}
				for(html::pixel_t* v : {&radius.top_left_y, &radius.top_right_y, &radius.bottom_right_y, &radius.bottom_left_y})
				{
					*v = html::pixel_t((float) *v * m.m22);
				}

				ctx.dc().set_transform({});
			}

			html::position inner = outer;
			inner.x = inner.x + html::pixel_t(static_cast<float>(w.left));
			inner.y = inner.y + html::pixel_t(static_cast<float>(w.top));
			inner.width = std::max(0_px, inner.width - html::pixel_t(static_cast<float>(w.left + w.right)));
			inner.height = std::max(0_px, inner.height - html::pixel_t(static_cast<float>(w.top + w.bottom)));

			const draw::path ring = draw::path::from_group(
				{render::rounded_rect(outer, radius), render::rounded_rect(inner, inner_radius(radius, w))}, draw::fill_rule::even_odd);
			ctx.dc().fill_path(ring, brush);
		}

		// solid sides of different colors, mitred at the corners
		void fill_mitred(draw_context& ctx, const draw::rect& o, const side_widths& w, const html::borders& borders)
		{
			const draw::rect i = {o.left + static_cast<float>(w.left), o.top + static_cast<float>(w.top),
			                      o.right - static_cast<float>(w.right), o.bottom - static_cast<float>(w.bottom)};

			auto fill = [&](const html::web_color& c, std::initializer_list<draw::point> points)
			{
				draw::path path;
				path.set_fill_rule(draw::fill_rule::even_odd);
				auto it = points.begin();
				path.move_to(*it++);
				for(; it != points.end(); ++it)
				{
					path.line_to(*it);
				}
				path.close();
				ctx.dc().fill_path(path, draw::paint::of(render::color(c)));
			};

			if(w.top > 0) fill(borders.top.color, {{o.left, o.top}, {o.right, o.top}, {i.right, i.top}, {i.left, i.top}});
			if(w.right > 0) fill(borders.right.color, {{o.right, o.top}, {o.right, o.bottom}, {i.right, i.bottom}, {i.right, i.top}});
			if(w.bottom > 0) fill(borders.bottom.color, {{o.right, o.bottom}, {o.left, o.bottom}, {i.left, i.bottom}, {i.right, i.bottom}});
			if(w.left > 0) fill(borders.left.color, {{o.left, o.bottom}, {o.left, o.top}, {i.left, i.top}, {i.left, i.bottom}});
		}

		// each side on its own
		void draw_sides(draw_context& ctx, const draw::rect& box, const side_widths& w, const html::borders& borders)
		{
			using corner = side_painter::corner;
			const html::border_radiuses& r = borders.radius;

			auto draw_side = [&](side_painter::real_side_t real_side, const html::border& border, double width, const draw::matrix& turn,
			                     double left, double top, double bottom, const corner& top_corner, const corner& bottom_corner)
			{
				if(width == 0) return;

				ctx.dc().set_transform(turn * ctx.target_matrix(ctx.world));

				side_painter s(ctx.dc(), left, top, bottom);
				s.real_side = real_side;
				s.color = border.color;
				s.style = border.style;
				s.width = width;
				s.top_corner = top_corner;
				s.bottom_corner = bottom_corner;
				s.draw();
			};
			auto turned = [&](float degrees)
			{
				return draw::matrix::rotation(degrees, {box.left, box.top});
			};
			auto corner_of = [](html::pixel_t x, html::pixel_t y, double width)
			{
				return corner{(float) x, (float) y, width};
			};

			const float l = box.left;
			const float t = box.top;
			draw_side(side_painter::right_side, borders.right, w.right, turned(180), l - box.width(), t - box.height(), t,
			          corner_of(r.bottom_right_x, r.bottom_right_y, w.bottom), corner_of(r.top_right_x, r.top_right_y, w.top));
			draw_side(side_painter::bottom_side, borders.bottom, w.bottom, turned(-90), l - box.height(), t, t + box.width(),
			          corner_of(r.bottom_left_x, r.bottom_left_y, w.left), corner_of(r.bottom_right_x, r.bottom_right_y, w.right));
			draw_side(side_painter::top_side, borders.top, w.top, turned(90), l, t - box.width(), t,
			          corner_of(r.top_right_x, r.top_right_y, w.right), corner_of(r.top_left_x, r.top_left_y, w.left));
			draw_side(side_painter::left_side, borders.left, w.left, {}, l, t, box.bottom, corner_of(r.top_left_x, r.top_left_y, w.top),
			          corner_of(r.bottom_left_x, r.bottom_left_y, w.bottom));
		}

		double width_of(const html::border& b)
		{
			return b.width != 0_px && b.style > html::border_style_hidden ? static_cast<double>((float) b.width) : 0.0;
		}
	} // namespace

	void paint_borders(draw_context& ctx, const clip_stack& clips, const html::borders& borders, const html::position& pos)
	{
		const side_widths w = {width_of(borders.left), width_of(borders.top), width_of(borders.right), width_of(borders.bottom)};
		if(w.left == 0 && w.top == 0 && w.right == 0 && w.bottom == 0) return;

		clips.sync(ctx);

		const std::pair<const html::border*, double> sides[4] = {
			{&borders.left, w.left}, {&borders.top, w.top}, {&borders.right, w.right}, {&borders.bottom, w.bottom}};

		bool solid = true;
		bool same_color = true;
		const html::web_color* color = nullptr;

		for(const auto& [side, width] : sides)
		{
			if(width == 0) continue;

			if(side->style != html::border_style_solid) solid = false;
			if(!color)
				color = &side->color;
			else if(!(*color == side->color))
				same_color = false;
		}

		const draw::rect box = render::rect(pos);
		const bool rounded = render::has_radius(borders.radius);
		if(solid && same_color)
		{
			const draw::paint brush = draw::paint::of(render::color(*color));
			if(rounded)
				fill_rounded(ctx, pos, borders.radius, w, brush);
			else
				fill_straight(ctx, box, w, brush);
		}
		else if(solid && !rounded)
		{
			fill_mitred(ctx, box, w, borders);
		}
		else
		{
			draw_sides(ctx, box, w, borders);
		}

		ctx.apply_world();
	}
} // namespace yurba::html::render
