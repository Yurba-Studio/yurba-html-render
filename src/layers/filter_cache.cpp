#include "filter_cache.h"
#include "bitmap_cache.h"
#include "../env.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace yurba::html::render
{
	namespace
	{
		// device px: the icons and badges this is for, not a blurred page
		constexpr uint64_t k_max_pixels = 256ull * 256;
		constexpr uint64_t k_budget = 2048ull * 1024;
		constexpr ULONGLONG k_idle_ms = 3000;

		// The content is drawn under the clips around it (a slider's overflow growing over a handle): the result holds
		// only for the same cut, so what cuts area is made part of the version. False if the cut can't be told.
		bool add_clips(const draw_context& ctx, const clip_stack& clips, const draw::rect& area, float left, float top, uint64_t& version)
		{
			auto mix = [&version](float v)
			{
				uint32_t bits = 0;
				memcpy(&bits, &v, sizeof(bits));
				version = (version ^ bits) * 1099511628211ull;
			};

			for(const auto& c : clips.clips())
			{
				const draw::matrix m = c.layers * ctx.base;
				const draw::rect r = m.bounds(render::rect(c.box));
				const bool rounded = render::has_radius(c.radius);

				const bool holds_all =
					!c.geometry && !rounded && r.left <= area.left && r.top <= area.top && r.right >= area.right && r.bottom >= area.bottom;
				if(holds_all) continue;
				if(c.geometry || !m.axis_aligned()) return false;

				mix(r.left - left);
				mix(r.top - top);
				mix(r.right - left);
				mix(r.bottom - top);

				if(rounded)
				{
					for(html::pixel_t v :
					    {c.radius.top_left_x, c.radius.top_left_y, c.radius.top_right_x, c.radius.top_right_y, c.radius.bottom_right_x,
					     c.radius.bottom_right_y, c.radius.bottom_left_x, c.radius.bottom_left_y})
					{
						mix(static_cast<float>(v));
					}
				}

				if(!version) version = 1;
			}

			return true;
		}

		// YURBA_HTML_FILTER_CACHE_LOG=<file>: what each filter draw found
		FILE* log_file()
		{
			static FILE* file = []
			{
				const char* name = getenv("YURBA_HTML_FILTER_CACHE_LOG");
				return name && *name ? fopen(name, "a") : nullptr;
			}();
			return file;
		}
	} // namespace

	bool filter_cache::enabled()
	{
		static const bool on = !env_is("YURBA_HTML_FILTER_CACHE", '0');
		return on;
	}

	filter_cache::answer filter_cache::find(const draw_context& ctx, const clip_stack& clips, const request& r)
	{
		const float left = std::floor(r.whole.left);
		const float top = std::floor(r.whole.top);
		const UINT w = static_cast<UINT>(std::ceil(r.whole.right) - left);
		const UINT h = static_cast<UINT>(std::ceil(r.whole.bottom) - top);
		const float phase_x = r.whole.left - left;
		const float phase_y = r.whole.top - top;

		draw::matrix linear = ctx.world;
		linear.dx = 0;
		linear.dy = 0;

		answer ret;
		uint64_t version = r.version;
		if(!add_clips(ctx, clips, r.whole, left, top, version)) return ret;
		if(w < 1 || h < 1 || static_cast<uint64_t>(w) * h > k_max_pixels) return ret;

		// all of it is being painted, not a part
		const bool whole = r.painted.left <= left && r.painted.top <= top && r.painted.right >= left + w && r.painted.bottom >= top + h;

		entry& e = m_entries[r.key];
		e.used = GetTickCount64();

		if(FILE* log = log_file())
		{
			fprintf(log, "%p v %016llx %ux%u %s%s%s\n", r.key, (unsigned long long) version, w, h,
			        !e.bitmap              ? "empty"
			        : e.version != version ? "version"
			                               : "same",
			        e.seen_version == version ? " seen" : "", whole ? " whole" : "");
			fflush(log);
		}

		if(e.bitmap && e.version == version && e.generation == ctx.generation() && e.scale == ctx.scale() && e.w == w && e.h == h &&
		   !memcmp(&e.linear, &linear, sizeof(linear)) && std::fabs(e.phase_x - phase_x) < 0.001f &&
		   std::fabs(e.phase_y - phase_y) < 0.001f)
		{
			ret.bitmap = e.bitmap;
			ret.at = {left, top};
			return ret;
		}

		// another context's draw (a tile, the controls over a video) keeps what the version still allows
		if(e.version != version || e.generation != ctx.generation()) e.bitmap.reset();

		// a part waits for a draw of the whole
		if(e.seen_version == version && whole)
		{
			ret.wanted = true;
			e.bitmap.reset();
			e.version = version;
			e.generation = ctx.generation();
			e.scale = ctx.scale();
			e.linear = linear;
			e.w = w;
			e.h = h;
			e.phase_x = phase_x;
			e.phase_y = phase_y;
		}
		e.seen_version = version;

		return ret;
	}

	void filter_cache::store(draw_context& ctx, const void* key, draw::image& result, float x, float y)
	{
		auto it = m_entries.find(key);
		if(it == m_entries.end()) return;

		entry& e = it->second;
		if(!make_room(m_entries, static_cast<uint64_t>(e.w) * e.h, k_budget)) return;

		draw::context& dc = ctx.dc();
		draw::bitmap_options options;
		options.target = true;
		draw::bitmap_ptr bitmap = dc.create_bitmap(e.w, e.h, options);
		if(!bitmap) return;

		ctx.pop_clips(0); // they belong to the current target
		dc.set_target(bitmap.get());
		dc.set_transform({});
		dc.clear({0, 0, 0, 0});

		// the entry's origin is the floor of the area, where the group started too
		const draw::point at = {x - std::floor(x), y - std::floor(y)};
		dc.draw_image(result, &at, nullptr, draw::interpolation::linear, draw::composite::source_over);

		dc.set_target(ctx.current().bitmap.get());
		ctx.apply_world();

		e.bitmap = bitmap;
	}

	void filter_cache::trim()
	{
		trim_cache(m_entries, k_idle_ms);
	}
} // namespace yurba::html::render
