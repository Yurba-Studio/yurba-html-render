#pragma once
#include "bitmap_pool.h"
#include "clip_stack.h"
#include "filter_cache.h"
#include <vector>

namespace yurba::html::render
{
	// The open layers of a drawing: transforms, and groups drawn into a bitmap of their own and composited when they end
	// (opacity, blend modes, masks, filters).
	class layer_stack
	{
		public:
			layer_stack(clip_stack& clips, bitmap_pool& pool, filter_cache& filters) : m_clips(clips), m_pool(pool), m_filters(filters) {}

			void push(draw_context& ctx, float opacity, const html::transform_matrix* transform, bool masked, const html::position* bounds,
			          int blend_mode);
			void begin_mask(draw_context& ctx);
			void set_mask_composite(draw_context& ctx, int op);
			void pop(draw_context& ctx);

			html::filter_draw push_filter(draw_context& ctx, const html::css_filter& filter, const html::position& bounds, const void* key,
			                              uint64_t version);
			void pop_filter(draw_context& ctx);

		private:
			struct layer
			{
					float opacity = 1;
					int blend = 0;
					draw::matrix saved_world;
					draw::matrix saved_layers;
					// has a target of its own
					bool group = false;

					bool masked = false;
					bool mask_started = false;
					// the mask layer being drawn has a group too, for its mask-composite
					bool mask_group = false;
					int mask_op = 0;

					bool is_filter = false;
					html::css_filter filter;
					// what is drawn into a filter's group is limited by the group, not by the area being painted
					draw::rect saved_paint_clip;
					// a kept result, drawn instead of the group
					draw::bitmap_ptr cached;
					draw::point cached_at;
					// the filter cache wants the result under this key
					const void* store_key = nullptr;
			};

			clip_stack& m_clips;
			bitmap_pool& m_pool;
			filter_cache& m_filters;
			std::vector<layer> m_layers;

			// area in root coordinates
			bool begin_group(draw_context& ctx, draw::rect area);
			draw_context::target end_group(draw_context& ctx);
			void end_mask_group(draw_context& ctx);
			void draw_group(draw_context& ctx, const layer& l);
			void composite_group(draw_context& ctx, const layer& l, const draw_context::target& content, const draw::bitmap_ptr& mask);
			void blend(draw_context& ctx, draw::image& image, const draw_context::target& at, int blend_mode);
			void draw_filtered(draw_context& ctx, const layer& l);
	};
} // namespace yurba::html::render
