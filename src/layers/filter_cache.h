#pragma once
#include "clip_stack.h"
#include <unordered_map>

namespace yurba::html::render
{
	// The results of small filters whose content says it is unchanged: the drop shadows of YouTube's player icons were
	// made again on each repaint of the controls, a group and a GPU flush each. One is kept once it is drawn twice unchanged.
	class filter_cache
	{
		public:
			struct request
			{
					const void* key = nullptr;
					uint64_t version = 0;
					// device px: all the result can cover, and the part of it being painted now
					draw::rect whole;
					draw::rect painted;
			};

			struct answer
			{
					// the result, drawn at `at` (root device px)
					draw::bitmap_ptr bitmap;
					draw::point at;
					// give the result to store() once made: the whole content is to be drawn for it
					bool wanted = false;
			};

			static bool enabled();

			answer find(const draw_context& ctx, const clip_stack& clips, const request& r);
			// result's origin is at x, y (root device px)
			void store(draw_context& ctx, const void* key, draw::image& result, float x, float y);
			void trim();

		private:
			struct entry
			{
					draw::bitmap_ptr bitmap;
					uint64_t version = 0;
					uint64_t seen_version = 0;
					uint64_t generation = 0;
					double scale = 0;
					// the world without its translation
					draw::matrix linear;
					UINT w = 0;
					UINT h = 0;
					// subpixel origin
					float phase_x = 0;
					float phase_y = 0;
					ULONGLONG used = 0;
			};

			std::unordered_map<const void*, entry> m_entries;
	};
} // namespace yurba::html::render
