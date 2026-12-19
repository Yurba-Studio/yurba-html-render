#pragma once
#include "../paint/geometry.h"
#include <optional>
#include <vector>

namespace yurba::html::render
{
	// The clips set on a container, each in the drawing coordinates that were current then.
	class clip_stack
	{
		public:
			struct clip
			{
					uint64_t id = 0;
					html::position box;
					html::border_radiuses radius;
					draw::matrix layers;
					// clip-path; box and radius unused then
					std::optional<draw::path> geometry;
			};

			void push(const html::position& box, const html::border_radiuses& radius);
			void push_shape(const html::clip_shape& shape);
			void pop();

			const std::vector<clip>& clips() const { return m_clips; }

			// product of the layer transforms
			draw::matrix layers;

			// makes the context's pushed clips these ones, and applies its world
			void sync(draw_context& ctx) const;

		private:
			std::vector<clip> m_clips;
	};

	// The pushes return what pop_rect_clip() needs: whether the clip is a layer of the context. They leave the world applied.
	bool push_rect_clip(draw_context& ctx, const draw::rect& rect);
	// to the box the background layer paints in, rounded as it is
	bool push_layer_clip(draw_context& ctx, const html::background_layer& layer);
	void pop_rect_clip(draw_context& ctx, bool as_layer);
} // namespace yurba::html::render
