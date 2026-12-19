#pragma once
#include "clip_stack.h"
#include <yurba/html/render/container.h>
#include <unordered_map>
#include <vector>

namespace yurba::html::render
{
	// Layers with an animated transform or opacity, kept as bitmaps. A layer is kept once it is drawn twice unchanged.
	class cached_layers
	{
		public:
			cached_layers(clip_stack& clips, container::layer_cache_stats& stats) : m_clips(clips), m_stats(stats) {}

			html::layer_cache begin(draw_context& ctx, const void* key, uint64_t version, const html::position& bounds, float opacity,
			                        const html::transform_matrix* transform);
			void end(draw_context& ctx);

			void trim();
			void clear();

			size_t count() const;
			uint64_t pixels() const;

		private:
			// device px, without the element's transform and opacity
			struct entry
			{
					draw::bitmap_ptr bitmap;
					uint64_t version = 0;
					uint64_t seen_version = 0;
					uint64_t generation = 0;
					double scale = 0;
					UINT w = 0;
					UINT h = 0;
					// subpixel origin
					float phase_x = 0;
					float phase_y = 0;
					ULONGLONG used = 0;
			};

			struct recording
			{
					const void* key = nullptr;
					float opacity = 1;
					draw::matrix layer_world;
					html::position bounds;
					draw::matrix saved_base;
					draw::matrix saved_world;
					draw::rect saved_paint_clip;
					clip_stack saved_clips;
			};

			clip_stack& m_clips;
			container::layer_cache_stats& m_stats;
			std::unordered_map<const void*, entry> m_entries;
			std::vector<recording> m_recordings;

			void draw(draw_context& ctx, const entry& e, const html::position& bounds, const draw::matrix& world, float opacity);
	};
} // namespace yurba::html::render
