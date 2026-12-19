#include "tile_painting.h"
#include <yurba/html/string_id.h>
#include <algorithm>
#include <chrono>
#include <optional>

namespace yurba::html::render
{
	namespace
	{
		constexpr size_t k_spare_tiles = 6;

		// raster thread: uses only the page's images and URLs, which are thread-safe
		class raster_container : public container
		{
			public:
				raster_container(std::shared_ptr<font_context> fonts, container* page) : container(std::move(fonts)), m_page(page) {}

				void make_url(const char* url, const char* basepath, std::string& out) override { m_page->make_url(url, basepath, out); }

				image_ptr get_image(const std::string& url) override { return m_page->get_image(url); }

				// canvases are the page's (one that draws them on other threads gives copies)
				draw::bitmap_ptr canvas_bitmap(html::uint_ptr canvas) override { return m_page->canvas_bitmap(canvas); }

				void set_caption(const char*) override {}

				void set_base_url(const char*) override {}

				void import_css(std::string&, const std::string&, std::string&) override {}

				void on_anchor_click(const char*, const html::element::ptr&) override {}

				void set_cursor(const char*) override {}

				void load_image(const char*, const char*, bool) override {}

				void on_mouse_event(const html::element::ptr&, html::mouse_event) override {}

				void get_viewport(html::position& viewport) const override { viewport = html::position(); }

			private:
				container* m_page;
		};
	} // namespace

	raster_worker::raster_worker(std::shared_ptr<tile_store> store, std::shared_ptr<font_context> fonts, draw::alpha alpha)
		: m_store(std::move(store)), m_fonts(std::move(fonts)), m_pool(alpha, k_spare_tiles)
	{
	}

	raster_worker::~raster_worker()
	{
		{
			std::lock_guard<std::mutex> guard(m_lock);
			m_stop = true;
			m_jobs.clear();
		}
		m_cv.notify_all();
		if(m_thread.joinable()) m_thread.join();
	}

	bool raster_worker::start()
	{
		try
		{
			m_thread = std::thread(
				[this, tag = html::thread_tag()]
				{
					html::set_thread_tag(tag);
					run();
				});
		}
		catch(...)
		{
			return false;
		}
		return true;
	}

	void raster_worker::enqueue(job&& j)
	{
		if(j.full) std::erase_if(m_jobs, [&](const job& waiting) { return waiting.y == j.y; });

		// after the tile's last waiting job, and visible after visible, so groups stay whole
		const auto last = std::find_if(m_jobs.rbegin(), m_jobs.rend(), [&](const job& waiting) { return waiting.y == j.y; });
		const auto after_same = last != m_jobs.rend() ? last.base() : m_jobs.begin();
		auto at = after_same != m_jobs.begin() ? after_same : m_jobs.end();
		if(j.visible)
		{
			const auto after_visible = std::find_if(m_jobs.begin(), m_jobs.end(), [](const job& waiting) { return !waiting.visible; });
			at = std::max(after_visible, after_same);
		}
		m_jobs.insert(at, std::move(j));
	}

	void raster_worker::post(job&& j)
	{
		{
			std::lock_guard<std::mutex> guard(m_lock);
			enqueue(std::move(j));
		}
		m_cv.notify_one();
	}

	void raster_worker::post(std::vector<job>&& jobs)
	{
		if(jobs.empty()) return;

		{
			std::lock_guard<std::mutex> guard(m_lock);
			for(auto& j : jobs)
			{
				enqueue(std::move(j));
			}
		}
		m_cv.notify_one();
	}

	void raster_worker::drop()
	{
		std::unique_lock<std::mutex> guard(m_lock);
		m_jobs.clear();
		m_cv.wait(guard, [this] { return !m_busy; });
		m_staged.clear();

		// they point to the page
		m_containers.clear();
	}

	size_t raster_worker::pending()
	{
		std::lock_guard<std::mutex> guard(m_lock);
		return m_jobs.size() + m_staged.size() + (m_busy ? 1 : 0);
	}

	bool raster_worker::pending(int y)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		auto same = [&](const auto& t)
		{
			return t.y == y;
		};
		return (m_busy && m_busy_y == y) || std::any_of(m_jobs.begin(), m_jobs.end(), same) ||
		       std::any_of(m_staged.begin(), m_staged.end(), same);
	}

	bool raster_worker::next_job(job& j, bool& stage)
	{
		std::unique_lock<std::mutex> guard(m_lock);

		// spare tiles (each a view-wide strip of GPU memory) are kept only while drawing goes on
		while(!m_cv.wait_for(guard, std::chrono::seconds(2), [this] { return m_stop || !m_jobs.empty(); }))
		{
			m_pool.clear();
			for(auto& [page, target] : m_containers)
			{
				if(target) target->trim_idle();
			}
		}
		if(m_stop) return false;

		j = std::move(m_jobs.front());
		m_jobs.pop_front();
		m_busy = true;
		m_busy_y = j.y;
		stage = j.visible && j.group && !m_jobs.empty() && m_jobs.front().visible && m_jobs.front().group == j.group;
		return true;
	}

	void raster_worker::run()
	{
		using clock = std::chrono::steady_clock;
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

		job j;
		bool stage = false;
		while(next_job(j, stage))
		{
			const auto started = clock::now();
			draw(j, stage);
			if(!stage) place_staged();

			m_drawn++;
			m_draw_us += std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - started).count();
			m_draw_kpx += static_cast<uint64_t>(j.area.right - j.area.left) * static_cast<uint64_t>(j.area.bottom - j.area.top) / 1000;

			const uint64_t seq = j.seq;
			{
				std::lock_guard<std::mutex> guard(m_lock);
				m_busy = false;
			}
			m_cv.notify_all();
			if(on_done) on_done(seq);

			// its list goes now, not with the next job
			j = {};
		}
	}

	raster_worker::base_tile raster_worker::base_for(const job& j)
	{
		base_tile ret;
		{
			// this group's staged drawing of the tile, else the shown one
			std::lock_guard<std::mutex> guard(m_lock);
			ret.any_staged = !m_staged.empty();
			const auto it = std::find_if(m_staged.rbegin(), m_staged.rend(),
			                             [&](const staged_tile& t) { return t.y == j.y && t.geometry == j.geometry; });
			if(it != m_staged.rend())
			{
				ret.bmp = it->bmp;
				return ret;
			}
		}
		ret.useless = !m_store->old_tile(j.geometry, j.y, j.seq, ret.bmp);
		return ret;
	}

	void raster_worker::replay(const job& j, container& target, draw_context& ctx) const
	{
		std::optional<glyph_fonts_scope> glyphs;
		if(j.glyph_fonts) glyphs.emplace();

		if(j.origin.x || j.origin.y)
		{
			ctx.base = ctx.base * draw::matrix::translation(static_cast<float>(-j.origin.x), static_cast<float>(-j.origin.y));
			ctx.world = ctx.base;
		}
		j.list->replay(&target, reinterpret_cast<html::uint_ptr>(&ctx));
	}

	void raster_worker::draw(job& j, bool stage)
	{
		draw::context& dc = draw::device::get().thread_context();
		if(dc.generation() != j.geometry.generation) return;

		const base_tile base = base_for(j);
		if(base.useless || (!j.full && !base.bmp)) return;

		staged_tile made;
		made.geometry = j.geometry;
		made.y = j.y;
		made.seq = j.seq;
		made.area = j.area;
		made.bmp = m_pool.get(dc, j.geometry.w, j.geometry.h);
		if(!made.bmp) return;

		auto& target = m_containers[j.page];
		if(!target) target = std::make_unique<raster_container>(m_fonts, j.page);

		const bool ok = paint_tile(dc, made.bmp, j.full ? nullptr : base.bmp.get(), j.area, j.geometry.scale, j.clear,
		                           [&](draw_context& ctx) { replay(j, *target, ctx); });
		target->trim_layer_cache();
		if(!ok) return;

		// a tile filling a hole is shown at once; it tears nothing
		if((stage && base.bmp) || base.any_staged)
			stage_tile(std::move(made));
		else
			place_tile(made);
	}

	void raster_worker::stage_tile(staged_tile&& t)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		const auto it = std::find_if(m_staged.begin(), m_staged.end(), [&](const staged_tile& other) { return other.y == t.y; });
		if(it != m_staged.end())
		{
			m_pool.put(it->bmp);
			m_staged.erase(it);
		}
		m_staged.push_back(std::move(t));
	}

	void raster_worker::place_tile(const staged_tile& t)
	{
		draw::bitmap_ptr replaced;
		const bool placed = m_store->place_tile(t.geometry, t.y, t.bmp, t.seq, t.area, replaced);
		m_pool.put(placed ? replaced : t.bmp);
		if(placed) m_store->tiles_placed();
	}

	void raster_worker::place_staged()
	{
		std::vector<staged_tile> staged;
		{
			std::lock_guard<std::mutex> guard(m_lock);
			staged.swap(m_staged);
		}
		if(staged.empty()) return;

		bool any_placed = false;
		m_store->lock_tiles();
		for(const auto& t : staged)
		{
			draw::bitmap_ptr replaced;
			const bool placed = m_store->place_tile(t.geometry, t.y, t.bmp, t.seq, t.area, replaced);
			m_pool.put(placed ? replaced : t.bmp);
			any_placed = any_placed || placed;
		}
		m_store->unlock_tiles();
		if(any_placed) m_store->tiles_placed();
	}
} // namespace yurba::html::render
