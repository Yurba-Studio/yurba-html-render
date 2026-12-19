#include <yurba/html/render/draw_context.h>
#include <algorithm>
#include <atomic>

namespace yurba::html::render
{
	namespace
	{
		uint64_t next_serial()
		{
			static std::atomic<uint64_t> serials{1};
			return serials++;
		}
	} // namespace

	draw_context::draw_context(draw::context& dc, draw::bitmap_ptr bitmap, double scale, const draw::rect& clip)
		: base(draw::matrix::scale(static_cast<float>(scale), static_cast<float>(scale))),
		  world(base),
		  paint_clip(clip),
		  m_dc(&dc),
		  m_scale(scale),
		  m_serial(next_serial()),
		  m_generation(dc.generation()),
		  m_opaque(bitmap && bitmap->alpha_mode() == draw::alpha::ignore)
	{
		target root;
		root.bitmap = std::move(bitmap);
		targets.push_back(std::move(root));
	}

	draw_context::~draw_context()
	{
		pop_clips(0);
	}

	draw::matrix draw_context::target_matrix(const draw::matrix& m) const
	{
		draw::matrix ret = m;
		ret.dx -= current().x;
		ret.dy -= current().y;
		return ret;
	}

	bool draw_context::over_opaque_fill(const draw::rect& r) const
	{
		return std::any_of(opaque_fills.begin(), opaque_fills.end(), [&](const draw::rect& f)
		                   { return r.left >= f.left && r.top >= f.top && r.right <= f.right && r.bottom <= f.bottom; });
	}

	void draw_context::pop_clips(size_t keep)
	{
		while(pushed.size() > keep)
		{
			if(pushed.back().layer)
				m_dc->pop_layer();
			else
				m_dc->pop_clip();
			pushed.pop_back();
		}
	}
} // namespace yurba::html::render
