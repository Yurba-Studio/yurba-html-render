#include "cached_layers.h"
#include "bitmap_cache.h"
#include "../env.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace yurba::html::render
{
	namespace
	{
		// device px
		constexpr uint64_t k_max_pixels = 4096ull * 1024;
		constexpr uint64_t k_budget = 16384ull * 1024;
		constexpr ULONGLONG k_idle_ms = 1000;

		// YURBA_HTML_LAYER_CACHE=0 disables the cache
		bool enabled()
		{
			static const bool on = !env_is("YURBA_HTML_LAYER_CACHE", '0');
			return on;
		}
	} // namespace

	// bitmap pixel u is content point bounds.x + (u - phase) / scale; whole-pixel moves are drawn unfiltered
	void cached_layers::draw(draw_context& ctx, const entry& e, const html::position& bounds, const draw::matrix& world, float opacity)
	{
		const float inv = static_cast<float>(1.0 / e.scale);
		draw::matrix m = draw::matrix::translation(-e.phase_x, -e.phase_y) * draw::matrix::scale(inv, inv) *
		                 draw::matrix::translation(static_cast<float>(bounds.x), static_cast<float>(bounds.y)) * world;
		m = ctx.target_matrix(m);

		draw::interpolation mode = draw::interpolation::linear;
		if(std::abs(m.m11 - 1) < 1e-4f && std::abs(m.m22 - 1) < 1e-4f && std::abs(m.m12) < 1e-4f && std::abs(m.m21) < 1e-4f)
		{
			m.m11 = 1;
			m.m12 = 0;
			m.m21 = 0;
			m.m22 = 1;

			constexpr float snap = 1.0f / 64;
			if(std::abs(m.dx - std::round(m.dx)) < snap && std::abs(m.dy - std::round(m.dy)) < snap)
			{
				m.dx = std::round(m.dx);
				m.dy = std::round(m.dy);
				mode = draw::interpolation::nearest;
			}
		}

		m_clips.sync(ctx);

		const draw::rect all = {0, 0, static_cast<float>(e.w), static_cast<float>(e.h)};
		ctx.dc().set_transform(m);
		ctx.dc().draw_bitmap(*e.bitmap, all, opacity, mode, &all);
		ctx.apply_world();
	}

	html::layer_cache cached_layers::begin(draw_context& ctx, const void* key, uint64_t version, const html::position& bounds,
	                                       float opacity, const html::transform_matrix* transform)
	{
		// counted again below when drawn or recorded
		m_stats.none++;
		if(opacity <= 0 || !enabled() || ctx.lost()) return html::layer_cache_none;

		const double scale = ctx.scale();
		const double x = static_cast<float>(bounds.x) * scale;
		const double y = static_cast<float>(bounds.y) * scale;
		const double left = std::floor(x);
		const double top = std::floor(y);
		const double w = std::ceil(x + static_cast<float>(bounds.width) * scale - left);
		const double h = std::ceil(y + static_cast<float>(bounds.height) * scale - top);

		const UINT max = draw::device::get().max_bitmap_size();
		if(w < 1 || h < 1 || w > max || h > max || w * h > static_cast<double>(k_max_pixels)) return html::layer_cache_none;

		const UINT width = static_cast<UINT>(w);
		const UINT height = static_cast<UINT>(h);

		draw::matrix world = ctx.world;
		if(transform) world = render::matrix(*transform) * world;

		entry& e = m_entries[key];
		e.used = GetTickCount64();

		if(e.bitmap && e.generation == ctx.generation() && e.version == version && e.scale == scale && e.w == width && e.h == height)
		{
			draw(ctx, e, bounds, world, opacity);
			m_stats.none--;
			m_stats.drawn++;
			return html::layer_cache_drawn;
		}

		e.bitmap.reset();
		if(e.seen_version != version)
		{
			e.seen_version = version;
			return html::layer_cache_none;
		}

		if(!make_room(m_entries, static_cast<uint64_t>(w * h), k_budget)) return html::layer_cache_none;

		draw::bitmap_options options;
		options.target = true;
		draw::bitmap_ptr bitmap = ctx.dc().create_bitmap(width, height, options);
		if(!bitmap) return html::layer_cache_none;

		e.bitmap = bitmap;
		e.version = version;
		e.generation = ctx.generation();
		e.scale = scale;
		e.w = width;
		e.h = height;
		e.phase_x = static_cast<float>(x - left);
		e.phase_y = static_cast<float>(y - top);

		recording r;
		r.key = key;
		r.opacity = opacity;
		r.layer_world = world;
		r.bounds = bounds;
		r.saved_base = ctx.base;
		r.saved_world = ctx.world;
		r.saved_paint_clip = ctx.paint_clip;
		r.saved_clips = std::exchange(m_clips, {});
		m_recordings.push_back(std::move(r));

		ctx.pop_clips(0);

		draw_context::target t;
		t.bitmap = bitmap;
		t.w = width;
		t.h = height;
		ctx.targets.push_back(t);

		ctx.dc().set_target(bitmap.get());
		ctx.dc().set_transform({});
		ctx.dc().clear({0, 0, 0, 0});

		ctx.base = draw::matrix::scale(static_cast<float>(scale), static_cast<float>(scale)) *
		           draw::matrix::translation(static_cast<float>(-left), static_cast<float>(-top));
		ctx.world = ctx.base;
		ctx.paint_clip = {0, 0, static_cast<float>(w), static_cast<float>(h)};
		ctx.apply_world();

		m_stats.none--;
		m_stats.recorded++;
		return html::layer_cache_record;
	}

	void cached_layers::end(draw_context& ctx)
	{
		if(m_recordings.empty()) return;

		recording r = std::move(m_recordings.back());
		m_recordings.pop_back();

		ctx.pop_clips(0);
		ctx.targets.pop_back();
		ctx.dc().set_target(ctx.current().bitmap.get());

		ctx.base = r.saved_base;
		ctx.world = r.saved_world;
		ctx.paint_clip = r.saved_paint_clip;
		m_clips = std::move(r.saved_clips);

		auto it = m_entries.find(r.key);
		if(it != m_entries.end() && it->second.bitmap) draw(ctx, it->second, r.bounds, r.layer_world, r.opacity);
		ctx.apply_world();
	}

	void cached_layers::trim()
	{
		trim_cache(m_entries, k_idle_ms);
	}

	void cached_layers::clear()
	{
		m_entries.clear();
	}

	size_t cached_layers::count() const
	{
		return std::count_if(m_entries.begin(), m_entries.end(), [](const auto& e) { return e.second.bitmap != nullptr; });
	}

	uint64_t cached_layers::pixels() const
	{
		return cached_pixels(m_entries);
	}
} // namespace yurba::html::render
