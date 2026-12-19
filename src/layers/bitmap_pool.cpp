#include "bitmap_pool.h"
#include <algorithm>

namespace yurba::html::render
{
	namespace
	{
		constexpr size_t k_max_free = 12;

		uint64_t pixels_of(const draw::bitmap_ptr& b)
		{
			return static_cast<uint64_t>(b->width()) * b->height();
		}
	} // namespace

	void bitmap_pool::recycle(const draw_context& ctx)
	{
		// bitmaps belong to the drawing's device
		if(ctx.generation() != m_generation)
		{
			clear();
			m_generation = ctx.generation();
		}

		if(ctx.serial() != m_serial)
		{
			for(auto& b : m_given_back)
			{
				m_free.push_back(std::move(b));
			}
			m_given_back.clear();
			m_serial = ctx.serial();
		}
	}

	draw::bitmap_ptr bitmap_pool::take(draw_context& ctx, UINT width, UINT height, draw::alpha alpha)
	{
		recycle(ctx);

		// the smallest that is large enough, unless it would waste too much
		const uint64_t most = 4ull * width * height + 65536;
		size_t best = m_free.size();
		for(size_t i = 0; i < m_free.size(); i++)
		{
			const draw::bitmap_ptr& b = m_free[i];
			if(b->alpha_mode() != alpha || b->width() < width || b->height() < height || pixels_of(b) > most) continue;
			if(best == m_free.size() || pixels_of(b) < pixels_of(m_free[best])) best = i;
		}

		if(best < m_free.size())
		{
			draw::bitmap_ptr ret = m_free[best];
			m_free.erase(m_free.begin() + best);
			return ret;
		}

		const UINT max = draw::device::get().max_bitmap_size();
		const UINT w = (width + 63) / 64 * 64;
		const UINT h = (height + 63) / 64 * 64;

		draw::bitmap_options options;
		options.target = true;
		options.mode = alpha;
		return ctx.dc().create_bitmap(std::min(w, max), std::min(h, max), options);
	}

	void bitmap_pool::give_back(draw_context& ctx, draw::bitmap_ptr bitmap)
	{
		if(!bitmap) return;

		recycle(ctx);
		m_given_back.push_back(std::move(bitmap));

		while(m_free.size() > k_max_free)
		{
			m_free.erase(
				std::max_element(m_free.begin(), m_free.end(), [](const auto& a, const auto& b) { return pixels_of(a) < pixels_of(b); }));
		}
	}

	void bitmap_pool::clear()
	{
		m_free.clear();
		m_given_back.clear();
	}

	uint64_t bitmap_pool::pixels() const
	{
		uint64_t ret = 0;
		for(const auto& b : m_free)
		{
			ret += pixels_of(b);
		}
		for(const auto& b : m_given_back)
		{
			ret += pixels_of(b);
		}
		return ret;
	}
} // namespace yurba::html::render
