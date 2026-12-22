#include "tile_painting.h"
#include <algorithm>
#include <cmath>

namespace yurba::html::render
{
	namespace
	{
		html::pixel_t css_px(double v)
		{
			return html::pixel_t(static_cast<float>(v));
		}

		// tile px -> CSS px, a pixel wider on each side
		html::position tile_clip(const RECT& area, double scale)
		{
			return html::position(css_px(area.left / scale - 1), css_px(area.top / scale - 1), css_px((area.right - area.left) / scale + 2),
			                      css_px((area.bottom - area.top) / scale + 2));
		}

		// the document set up to draw a tile while it lives
		class tile_setup
		{
			public:
				tile_setup(html::document& doc, const tile_geometry& g, const tile_part& part) : m_doc(doc)
				{
					if(part.content_only) doc.set_draw_mode(html::document::draw_content);
					doc.set_fixed_origin(css_px(0), css_px((part.view_top - part.y) / g.scale));
				}

				~tile_setup()
				{
					m_doc.set_fixed_origin(css_px(0), css_px(0));
					m_doc.set_draw_mode(html::document::draw_all);
				}

				tile_setup(const tile_setup&) = delete;
				tile_setup& operator=(const tile_setup&) = delete;

			private:
				html::document& m_doc;
		};
	} // namespace

	int scroll_grid(double scale)
	{
		for(int k = 1; k <= 32; k++)
		{
			const double css = k / scale;
			if(std::abs(css - std::floor(css + 0.5)) < 1e-4) return k;
		}
		return 1;
	}

	int tile_height(double scale)
	{
		const int grid = scroll_grid(scale);
		return std::max(grid, (512 / grid) * grid);
	}

	tile* find_tile(std::vector<tile>& tiles, int y)
	{
		auto it = std::find_if(tiles.begin(), tiles.end(), [&](const tile& t) { return t.y == y; });
		return it != tiles.end() ? &*it : nullptr;
	}

	bool replace_tile(std::vector<tile>& tiles, int y, const draw::bitmap_ptr& bmp, uint64_t seq, draw::bitmap_ptr& replaced)
	{
		tile* t = find_tile(tiles, y);
		if(!t)
		{
			tiles.push_back({y, bmp, seq});
			return true;
		}
		if(t->seq >= seq) return false;

		replaced = t->bmp;
		t->bmp = bmp;
		t->seq = seq;
		return true;
	}

	draw::bitmap_ptr tile_pool::get(draw::context& dc, int w, int h)
	{
		// one the compositor still shows is held elsewhere too
		auto it = std::find_if(m_bitmaps.begin(), m_bitmaps.end(), [&](const draw::bitmap_ptr& b)
		                       { return b.use_count() == 1 && static_cast<int>(b->width()) == w && static_cast<int>(b->height()) == h; });
		if(it != m_bitmaps.end())
		{
			draw::bitmap_ptr bmp = std::move(*it);
			m_bitmaps.erase(it);
			return bmp;
		}

		draw::bitmap_options options;
		options.target = true;
		options.mode = m_alpha;
		return dc.create_bitmap(w, h, options);
	}

	void tile_pool::put(draw::bitmap_ptr bmp)
	{
		if(!bmp) return;

		if(m_bitmaps.size() >= m_max) m_bitmaps.erase(m_bitmaps.begin());
		m_bitmaps.push_back(std::move(bmp));
	}

	bool paint_tile(draw::context& dc, const draw::bitmap_ptr& bmp, draw::bitmap* old, const RECT& area, double scale,
	                const draw::color& clear, const std::function<void(draw_context&)>& paint)
	{
		if(old) bmp->copy_from(nullptr, *old, nullptr);

		dc.set_target(bmp.get());
		dc.begin_draw();
		dc.set_transform({});

		const draw::rect clip = {static_cast<float>(area.left), static_cast<float>(area.top), static_cast<float>(area.right),
		                         static_cast<float>(area.bottom)};
		dc.push_clip(clip, true);
		dc.clear(clear);
		{
			// its clips are popped with it
			draw_context ctx(dc, bmp, scale, clip);
			paint(ctx);
		}
		dc.set_transform({});
		dc.pop_clip();

		const bool ok = dc.end_draw();
		dc.set_target(nullptr);
		return ok;
	}

	std::shared_ptr<html::display_list> record_tile(html::document& doc, const tile_geometry& g, const tile_part& part)
	{
		const html::position clip = tile_clip(part.area, g.scale);
		const tile_setup setup(doc, g, part);
		return doc.record(css_px(-g.left / g.scale), css_px(-part.y / g.scale), &clip);
	}

	bool draw_tile_here(tile_store& store, tile_pool& pool, draw::context& dc, html::document& doc, const tile_geometry& g, tile_part part,
	                    uint64_t seq, const draw::color& clear)
	{
		draw::bitmap_ptr old;
		if(!store.old_tile(g, part.y, seq, old)) return true;

		const draw::bitmap_ptr bmp = pool.get(dc, g.w, g.h);
		if(!bmp) return false;

		const RECT full = g.full();
		if(!old || EqualRect(&part.area, &full))
		{
			part.area = full;
			old.reset();
		}

		const bool ok =
			paint_tile(dc, bmp, old.get(), part.area, g.scale, clear,
		               [&](draw_context& ctx)
		               {
						   const html::position clip = tile_clip(part.area, g.scale);
						   const tile_setup setup(doc, g, part);
						   doc.draw(reinterpret_cast<html::uint_ptr>(&ctx), css_px(-g.left / g.scale), css_px(-part.y / g.scale), &clip);
					   });
		if(!ok) return false;

		draw::bitmap_ptr replaced;
		const bool placed = store.place_tile(g, part.y, bmp, seq, part.area, replaced);
		pool.put(placed ? replaced : bmp);
		return true;
	}
} // namespace yurba::html::render
