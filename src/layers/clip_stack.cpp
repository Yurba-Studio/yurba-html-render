#include "clip_stack.h"
#include <yurba/svg/svg.h>
#include <atomic>

namespace yurba::html::render
{
	namespace
	{
		draw::path polygon_path(const std::vector<float>& points)
		{
			draw::path ret;
			if(points.size() < 2) return ret;

			ret.move_to({points[0], points[1]});
			for(size_t i = 2; i + 1 < points.size(); i += 2)
			{
				ret.line_to({points[i], points[i + 1]});
			}
			ret.close();

			return ret;
		}

		draw::path svg_data_path(const html::clip_shape& shape)
		{
			draw::path ret;

			std::vector<uint8_t> verbs;
			std::vector<float> values;
			if(!yurba::svg::parsePath(shape.path, verbs, values)) return ret;

			const float* v = values.data();
			auto next = [&]()
			{
				v += 2;
				return draw::point{v[-2] + shape.x, v[-1] + shape.y};
			};

			draw::point start;
			bool open = false;
			for(uint8_t verb : verbs)
			{
				if(verb == 0)
				{
					start = next();
					ret.move_to(start);
					open = true;
					continue;
				}
				if(verb == 3)
				{
					if(open) ret.close();
					open = false;
					continue;
				}

				// after a close the path goes on from where it started
				if(!open) ret.move_to(start);
				open = true;

				if(verb == 1)
				{
					ret.line_to(next());
					continue;
				}

				const draw::point first = next();
				const draw::point second = next();
				ret.cubic_to(first, second, next());
			}

			return ret;
		}

		std::optional<draw::path> shape_path(const html::clip_shape& shape)
		{
			switch(shape.kind)
			{
			case html::clip_shape::k_rect:
				return render::rounded_rect(shape.rect, shape.radius);
			case html::clip_shape::k_ellipse:
				return draw::path::from_ellipse({shape.cx, shape.cy}, shape.rx, shape.ry);
			case html::clip_shape::k_polygon:
			case html::clip_shape::k_path:
			{
				draw::path ret = shape.kind == html::clip_shape::k_polygon ? polygon_path(shape.points) : svg_data_path(shape);
				ret.set_fill_rule(shape.evenodd ? draw::fill_rule::even_odd : draw::fill_rule::nonzero);
				return ret;
			}
			}
			return std::nullopt;
		}

		void push_mask(draw_context& ctx, const draw::path& mask, const draw::matrix& m)
		{
			draw::layer l;
			l.mask = &mask;

			ctx.dc().set_transform(m);
			ctx.dc().push_layer(l);
		}
	} // namespace

	void clip_stack::push(const html::position& box, const html::border_radiuses& radius)
	{
		// process-wide: a frame's document draws with a copy of its parent's clips
		static std::atomic<uint64_t> next_id{1};

		clip c;
		c.id = next_id++;
		c.box = box;
		c.radius = radius;
		c.layers = layers;
		m_clips.push_back(std::move(c));
	}

	void clip_stack::push_shape(const html::clip_shape& shape)
	{
		// separate from push()'s ids
		static std::atomic<uint64_t> next_id{1ull << 62};

		clip c;
		c.id = next_id++;
		c.layers = layers;
		// an invalid shape clips everything: the empty box stays
		c.geometry = shape_path(shape);
		m_clips.push_back(std::move(c));
	}

	void clip_stack::pop()
	{
		if(!m_clips.empty()) m_clips.pop_back();
	}

	void clip_stack::sync(draw_context& ctx) const
	{
		size_t keep = 0;
		while(keep < ctx.pushed.size() && keep < m_clips.size() && ctx.pushed[keep].id == m_clips[keep].id)
			keep++;
		ctx.pop_clips(keep);

		for(size_t i = keep; i < m_clips.size(); i++)
		{
			const clip& c = m_clips[i];
			const draw::matrix m = ctx.target_matrix(c.layers * ctx.base);
			const bool plain = !c.geometry && m.axis_aligned() && !render::has_radius(c.radius);

			if(plain)
			{
				ctx.dc().set_transform({});
				ctx.dc().push_clip(m.bounds(render::rect(c.box)));
			}
			else if(c.geometry)
			{
				push_mask(ctx, *c.geometry, m);
			}
			else
			{
				push_mask(ctx, render::rounded_rect(c.box, c.radius), m);
			}

			ctx.pushed.push_back({c.id, !plain});
		}

		ctx.apply_world();
	}

	bool push_rect_clip(draw_context& ctx, const draw::rect& rect)
	{
		const draw::matrix m = ctx.target_matrix(ctx.world);
		if(!m.axis_aligned())
		{
			push_mask(ctx, draw::path::from_rect(rect), m);
			return true;
		}

		ctx.dc().set_transform({});
		ctx.dc().push_clip(m.bounds(rect));
		ctx.dc().set_transform(m);
		return false;
	}

	bool push_layer_clip(draw_context& ctx, const html::background_layer& layer)
	{
		const draw::rect border = render::rect(layer.border_box);
		const draw::rect clip = render::rect(layer.clip_box);

		if(!render::has_radius(layer.border_radius) ||
		   render::corners_hidden(layer.border_box, layer.border_radius, intersect(visible_area(ctx), clip)))
		{
			return push_rect_clip(ctx, intersect(border, clip));
		}

		draw::path mask = render::rounded_rect(layer.border_box, layer.border_radius);

		// the intersection is costly, so only when the clip box cuts the rounded box
		if(clip.left > border.left || clip.top > border.top || clip.right < border.right || clip.bottom < border.bottom)
		{
			mask = mask.combined(draw::path::from_rect(clip), draw::combine::intersect);
		}

		push_mask(ctx, mask, ctx.target_matrix(ctx.world));
		return true;
	}

	void pop_rect_clip(draw_context& ctx, bool as_layer)
	{
		if(as_layer)
			ctx.dc().pop_layer();
		else
			ctx.dc().pop_clip();
	}
} // namespace yurba::html::render
