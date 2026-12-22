#include "layer_stack.h"
#include "filters.h"
#include <algorithm>

namespace yurba::html::render
{
	namespace
	{
		draw::blend_mode blend_mode_of(int mode)
		{
			switch(mode)
			{
			case html::mix_blend_mode_multiply:
				return draw::blend_mode::multiply;
			case html::mix_blend_mode_screen:
				return draw::blend_mode::screen;
			case html::mix_blend_mode_overlay:
				return draw::blend_mode::overlay;
			case html::mix_blend_mode_darken:
				return draw::blend_mode::darken;
			case html::mix_blend_mode_lighten:
				return draw::blend_mode::lighten;
			case html::mix_blend_mode_color_dodge:
				return draw::blend_mode::color_dodge;
			case html::mix_blend_mode_color_burn:
				return draw::blend_mode::color_burn;
			case html::mix_blend_mode_hard_light:
				return draw::blend_mode::hard_light;
			case html::mix_blend_mode_soft_light:
				return draw::blend_mode::soft_light;
			case html::mix_blend_mode_difference:
				return draw::blend_mode::difference;
			case html::mix_blend_mode_exclusion:
				return draw::blend_mode::exclusion;
			case html::mix_blend_mode_hue:
				return draw::blend_mode::hue;
			case html::mix_blend_mode_saturation:
				return draw::blend_mode::saturation;
			case html::mix_blend_mode_color:
				return draw::blend_mode::color;
			case html::mix_blend_mode_luminosity:
				return draw::blend_mode::luminosity;
			default:
				return draw::blend_mode::multiply;
			}
		}

		// the mask layer is the source, the layers below it the destination
		draw::composite mask_composite_of(int op)
		{
			switch(op)
			{
			case html::mask_composite_subtract:
				return draw::composite::source_out;
			case html::mask_composite_intersect:
				return draw::composite::source_in;
			case html::mask_composite_exclude:
				return draw::composite::xor_;
			default:
				return draw::composite::source_over;
			}
		}

		draw::rect area_of(const draw_context::target& t)
		{
			return {t.x, t.y, t.x + t.w, t.y + t.h};
		}

		draw::rect used_part(const draw_context::target& t)
		{
			return {0, 0, static_cast<float>(t.w), static_cast<float>(t.h)};
		}
	} // namespace

	bool layer_stack::begin_group(draw_context& ctx, draw::rect area)
	{
		ctx.pop_clips(0);
		if(empty(area)) area = {0, 0, 1, 1};

		const UINT max = draw::device::get().max_bitmap_size();
		draw_context::target t;
		t.x = area.left;
		t.y = area.top;
		t.w = std::min(static_cast<UINT>(std::max(1.0f, area.width())), max);
		t.h = std::min(static_cast<UINT>(std::max(1.0f, area.height())), max);
		t.bitmap = m_pool.take(ctx, t.w, t.h);
		if(!t.bitmap) return false;

		ctx.targets.push_back(t);
		ctx.dc().set_target(t.bitmap.get());
		ctx.dc().set_transform({});
		ctx.dc().clear({0, 0, 0, 0});
		ctx.apply_world();
		return true;
	}

	draw_context::target layer_stack::end_group(draw_context& ctx)
	{
		ctx.pop_clips(0);

		// the last one is the context's own
		if(ctx.targets.size() <= 1) return {};

		draw_context::target t = ctx.targets.back();
		ctx.targets.pop_back();
		ctx.dc().set_target(ctx.current().bitmap.get());
		return t;
	}

	void layer_stack::blend(draw_context& ctx, draw::image& image, const draw_context::target& at, int blend_mode)
	{
		draw::context& dc = ctx.dc();
		const auto& cur = ctx.current();
		const draw::point pos = {at.x - cur.x, at.y - cur.y};
		const draw::rect used = used_part(at);

		if(blend_mode == html::mix_blend_mode_normal)
		{
			dc.set_transform({});
			dc.draw_image(image, &pos, &used, draw::interpolation::nearest, draw::composite::source_over);
			ctx.apply_world();
			return;
		}

		// copied: a target can't be an effect input while being drawn on
		draw::bitmap_ptr backdrop = m_pool.take(ctx, at.w, at.h, cur.bitmap->alpha_mode());
		if(!backdrop) return;

		const UINT32 left = static_cast<UINT32>(std::max(0.0f, pos.x));
		const UINT32 top = static_cast<UINT32>(std::max(0.0f, pos.y));
		const UINT32 right = std::min(static_cast<UINT32>(std::max(0.0f, pos.x + at.w)), cur.bitmap->width());
		const UINT32 bottom = std::min(static_cast<UINT32>(std::max(0.0f, pos.y + at.h)), cur.bitmap->height());
		if(right > left && bottom > top)
		{
			const draw::point origin = {0, 0};
			const draw::rect from = {(float) left, (float) top, (float) right, (float) bottom};
			backdrop->copy_from(&origin, *cur.bitmap, &from);
		}

		if(draw::effect_ptr effect = dc.create_effect(draw::effect::kind::blend))
		{
			effect->set_input(0, backdrop.get());
			effect->set_input(1, &image);
			effect->set_blend(blend_mode_of(blend_mode));
			dc.set_transform({});
			dc.draw_image(*effect, &pos, &used, draw::interpolation::nearest, draw::composite::bounded_source_copy);
			ctx.apply_world();
		}
		m_pool.give_back(ctx, backdrop);
	}

	void layer_stack::push(draw_context& ctx, float opacity, const html::transform_matrix* transform, bool masked,
	                       const html::position* bounds, int blend_mode)
	{
		layer l;
		l.opacity = opacity;
		l.blend = blend_mode;
		l.masked = masked;
		l.saved_world = ctx.world;
		l.saved_layers = m_clips.layers;

		const bool group = opacity < 1.0f || masked || blend_mode != html::mix_blend_mode_normal;
		l.group = group && begin_group(ctx, device_area(ctx, bounds));

		if(transform)
		{
			const draw::matrix m = render::matrix(*transform);
			ctx.world = m * ctx.world;
			m_clips.layers = m * m_clips.layers;
		}

		ctx.apply_world();
		m_layers.push_back(std::move(l));
	}

	void layer_stack::begin_mask(draw_context& ctx)
	{
		if(m_layers.empty()) return;

		layer& l = m_layers.back();
		if(!l.masked || l.mask_started || !l.group) return;

		l.mask_started = begin_group(ctx, area_of(ctx.current()));
	}

	// a non-add mask layer gets its own group, composited when the next layer starts or the mask ends
	void layer_stack::set_mask_composite(draw_context& ctx, int op)
	{
		if(m_layers.empty() || !m_layers.back().mask_started) return;

		end_mask_group(ctx);
		if(op == html::mask_composite_add) return;

		if(begin_group(ctx, area_of(ctx.current())))
		{
			m_layers.back().mask_group = true;
			m_layers.back().mask_op = op;
		}
	}

	void layer_stack::end_mask_group(draw_context& ctx)
	{
		layer& l = m_layers.back();
		if(!l.mask_group) return;
		l.mask_group = false;

		const draw_context::target group = end_group(ctx);
		if(!group.bitmap) return;

		const auto& cur = ctx.current();
		const draw::point at = {group.x - cur.x, group.y - cur.y};
		const draw::rect used = used_part(group);
		ctx.dc().set_transform({});
		ctx.dc().draw_image(*group.bitmap, &at, &used, draw::interpolation::nearest, mask_composite_of(l.mask_op));
		ctx.apply_world();

		m_pool.give_back(ctx, group.bitmap);
	}

	void layer_stack::pop(draw_context& ctx)
	{
		if(m_layers.empty()) return;

		end_mask_group(ctx);

		const layer l = std::move(m_layers.back());
		m_layers.pop_back();

		if(l.group) draw_group(ctx, l);

		ctx.world = l.saved_world;
		m_clips.layers = l.saved_layers;
		ctx.apply_world();
	}

	void layer_stack::draw_group(draw_context& ctx, const layer& l)
	{
		const bool plain = !l.masked && l.opacity < 1.0f && l.blend == html::mix_blend_mode_normal;

		draw_context::target mask;
		if(l.mask_started) mask = end_group(ctx);
		const draw_context::target content = end_group(ctx);

		if(!content.bitmap)
		{
			m_pool.give_back(ctx, mask.bitmap);
			return;
		}

		if(plain)
		{
			const auto& cur = ctx.current();
			const float x = content.x - cur.x;
			const float y = content.y - cur.y;
			const draw::rect used = used_part(content);
			ctx.dc().set_transform({});
			ctx.dc().draw_bitmap(*content.bitmap, {x, y, x + content.w, y + content.h}, l.opacity, draw::interpolation::nearest, &used);
		}
		else if(!l.masked || mask.bitmap)
		{
			composite_group(ctx, l, content, mask.bitmap);
		}

		m_pool.give_back(ctx, mask.bitmap);
		m_pool.give_back(ctx, content.bitmap);
	}

	void layer_stack::composite_group(draw_context& ctx, const layer& l, const draw_context::target& content, const draw::bitmap_ptr& mask)
	{
		std::shared_ptr<draw::image> result = content.bitmap;

		if(mask)
		{
			if(draw::effect_ptr masked = ctx.dc().create_effect(draw::effect::kind::alpha_mask))
			{
				masked->set_input(0, content.bitmap.get());
				masked->set_input(1, mask.get());
				result = masked;
			}
		}

		if(l.opacity < 1.0f)
		{
			if(draw::effect_ptr fade = ctx.dc().create_effect(draw::effect::kind::opacity))
			{
				fade->set_input(0, result.get());
				fade->set_opacity(l.opacity);
				result = fade;
			}
		}

		blend(ctx, *result, content, l.blend);
	}

	html::filter_draw layer_stack::push_filter(draw_context& ctx, const html::css_filter& filter, const html::position& bounds,
	                                           const void* key, uint64_t version)
	{
		const float margin = filter_margin(filter, ctx.world);
		const draw::rect area = device_area(ctx, &bounds, margin);

		layer l;
		l.is_filter = true;
		l.filter = filter;
		l.saved_world = ctx.world;
		l.saved_layers = m_clips.layers;
		l.saved_paint_clip = ctx.paint_clip;

		// version 0: the content can't say whether it changed
		if(version && key && filter_cache::enabled() && !ctx.lost())
		{
			filter_cache::request r;
			r.key = key;
			r.version = version;
			r.whole = expanded(ctx.world.bounds(render::rect(bounds)), margin);
			r.painted = area;

			const filter_cache::answer found = m_filters.find(ctx, m_clips, r);
			if(found.bitmap)
			{
				l.cached = found.bitmap;
				l.cached_at = found.at;
				m_layers.push_back(std::move(l));
				return html::filter_draw_none;
			}
			if(found.wanted) l.store_key = key;
		}

		l.group = begin_group(ctx, area);

		// The blur of a pixel needs the content around it. A layer inside the group (the element's own opacity) took
		// the area being painted for its size and left that margin empty: the blurred glow was darker along the edges
		// of every repainted area, a visible rectangle after a hover.
		if(l.group && !empty(area)) ctx.paint_clip = area;

		const bool all = l.store_key != nullptr;
		m_layers.push_back(std::move(l));
		return all ? html::filter_draw_all : html::filter_draw_clip;
	}

	void layer_stack::pop_filter(draw_context& ctx)
	{
		if(m_layers.empty() || !m_layers.back().is_filter) return;

		const layer l = std::move(m_layers.back());
		m_layers.pop_back();

		if(l.cached)
		{
			m_clips.sync(ctx);

			const auto& cur = ctx.current();
			const draw::point at = {l.cached_at.x - cur.x, l.cached_at.y - cur.y};
			ctx.dc().set_transform({});
			ctx.dc().draw_image(*l.cached, &at, nullptr, draw::interpolation::nearest, draw::composite::source_over);
		}
		else if(l.group)
		{
			draw_filtered(ctx, l);
		}

		ctx.paint_clip = l.saved_paint_clip;
		ctx.world = l.saved_world;
		ctx.apply_world();
	}

	void layer_stack::draw_filtered(draw_context& ctx, const layer& l)
	{
		const draw_context::target content = end_group(ctx);
		if(!content.bitmap) return;

		std::shared_ptr<draw::image> result = filter_image(ctx.dc(), content.bitmap, l.filter, ctx.world);

		// ancestor clips apply to the filtered result
		m_clips.sync(ctx);

		const auto& cur = ctx.current();
		const draw::point at = {content.x - cur.x, content.y - cur.y};
		ctx.dc().set_transform({});
		ctx.dc().draw_image(*result, &at, nullptr, draw::interpolation::linear, draw::composite::source_over);
		if(l.store_key) m_filters.store(ctx, l.store_key, *result, content.x, content.y);

		m_pool.give_back(ctx, content.bitmap);
	}
} // namespace yurba::html::render
