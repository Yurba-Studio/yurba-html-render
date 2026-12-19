#pragma once
#include <yurba/html/render/draw_context.h>
#include <vector>

namespace yurba::html::render
{
	// Bitmaps for groups. The drawing happens later, in batches, so one given back is taken again only in the next drawing.
	class bitmap_pool
	{
		public:
			// at least width x height; null if it can't be made
			draw::bitmap_ptr take(draw_context& ctx, UINT width, UINT height, draw::alpha alpha = draw::alpha::premultiplied);
			void give_back(draw_context& ctx, draw::bitmap_ptr bitmap);
			void clear();

			size_t count() const { return m_free.size() + m_given_back.size(); }

			uint64_t pixels() const;

		private:
			std::vector<draw::bitmap_ptr> m_free;
			std::vector<draw::bitmap_ptr> m_given_back;
			uint64_t m_serial = 0;
			uint64_t m_generation = 0;

			void recycle(const draw_context& ctx);
	};
} // namespace yurba::html::render
