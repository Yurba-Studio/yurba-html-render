#pragma once
#include <yurba/html/display_list.h>
#include <yurba/html/render/base.h>
#include <yurba/html/render/container.h>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// View-wide document strips: the page thread records changes, the raster thread replays them into tiles.
namespace yurba::html::render
{
	// geometry.w x geometry.h device pixels at (geometry.left, y) of the document
	struct tile
	{
			int y = 0;
			draw::bitmap_ptr bmp;
			// the newest wins
			uint64_t seq = 0;
	};

	struct tile_geometry
	{
			// of the device
			uint64_t generation = 0;
			// device px
			int w = 0;
			int h = 0;
			// horizontal scroll, device px
			int left = 0;
			// device px per CSS px
			double scale = 0;

			RECT full() const { return RECT{0, 0, w, h}; }

			bool operator==(const tile_geometry&) const = default;

			// the scale belongs to the host for a store's tiles
			bool same_tiles(uint64_t gen, int tw, int th, int tl) const { return generation == gen && w == tw && h == th && left == tl; }
	};

	// device px step at which whole CSS px fall
	int scroll_grid(double scale);
	int tile_height(double scale);

	tile* find_tile(std::vector<tile>& tiles, int y);
	// false if the existing drawing is as new
	bool replace_tile(std::vector<tile>& tiles, int y, const draw::bitmap_ptr& bmp, uint64_t seq, draw::bitmap_ptr& replaced);

	// where the host keeps and shows tiles
	class tile_store
	{
		public:
			virtual ~tile_store() = default;

			// false if drawing seq is useless: new geometry or a newer drawing
			virtual bool old_tile(const tile_geometry& g, int y, uint64_t seq, draw::bitmap_ptr& old) = 0;
			// area: drawn part, tile px; false if useless
			virtual bool place_tile(const tile_geometry& g, int y, const draw::bitmap_ptr& bmp, uint64_t seq, const RECT& area,
			                        draw::bitmap_ptr& replaced) = 0;

			virtual void tiles_placed() {}

			// no frame may show part of a group
			virtual void lock_tiles() {}

			virtual void unlock_tiles() {}
	};

	// takes only bitmaps nobody else holds; single-threaded
	class tile_pool
	{
		public:
			explicit tile_pool(draw::alpha alpha, size_t max = 4) : m_alpha(alpha), m_max(max) {}

			draw::bitmap_ptr get(draw::context& dc, int w, int h);
			void put(draw::bitmap_ptr bmp);

			void clear() { m_bitmaps.clear(); }

			bool empty() const { return m_bitmaps.empty(); }

		private:
			draw::alpha m_alpha;
			size_t m_max;
			std::vector<draw::bitmap_ptr> m_bitmaps;
	};

	struct tile_part
	{
			int y = 0;
			// tile px
			RECT area = {};
			// device px scroll for fixed boxes
			int view_top = 0;
			// skips the host's layers
			bool content_only = false;
	};

	// tile coordinates, CSS px
	std::shared_ptr<html::display_list> record_tile(html::document& doc, const tile_geometry& g, const tile_part& part);
	// false if the device was lost; the host then redraws everything
	bool draw_tile_here(tile_store& store, tile_pool& pool, draw::context& dc, html::document& doc, const tile_geometry& g, tile_part part,
	                    uint64_t seq, const draw::color& clear);

	class raster_worker
	{
		public:
			struct job
			{
					tile_geometry geometry;
					// document device px
					int y = 0;
					// tile px; the rest comes from the old tile
					RECT area = {};
					// the list's device px at the tile's corner
					POINT origin = {};
					bool full = false;
					bool visible = false;
					// one paint's visible jobs, shown together
					uint64_t group = 0;
					uint64_t seq = 0;
					// tile coordinates, CSS px
					std::shared_ptr<html::display_list> list;
					// valid until drop()
					container* page = nullptr;
					draw::color clear = {1, 1, 1, 1};
					// the list's font handles are glyph_text (read from another process)
					bool glyph_fonts = false;
			};

			raster_worker(std::shared_ptr<tile_store> store, std::shared_ptr<font_context> fonts, draw::alpha alpha);
			~raster_worker();
			bool start();

			// page thread
			void post(job&& j);
			// one paint's jobs; their visible changes reach the screen together
			void post(std::vector<job>&& jobs);
			// must be called before the jobs' page is released
			void drop();
			size_t pending();
			bool pending(int y);

			std::atomic<uint64_t> m_drawn{0};
			std::atomic<uint64_t> m_draw_us{0};
			std::atomic<uint64_t> m_draw_kpx{0};
			// raster thread, after each job (drawn or not): the GPU process tells the page what is done
			std::function<void(uint64_t seq)> on_done;

		private:
			struct staged_tile
			{
					tile_geometry geometry;
					int y = 0;
					uint64_t seq = 0;
					RECT area = {};
					draw::bitmap_ptr bmp;
			};

			// what a job's drawing goes over
			struct base_tile
			{
					draw::bitmap_ptr bmp;
					// other drawings are staged, so this one must be too
					bool any_staged = false;
					// the store has no use for the job
					bool useless = false;
			};

			std::shared_ptr<tile_store> m_store;
			std::shared_ptr<font_context> m_fonts;
			std::thread m_thread;
			std::condition_variable m_cv;
			// raster thread only
			std::map<container*, std::unique_ptr<container>> m_containers;
			tile_pool m_pool;

			// guards the fields below
			std::mutex m_lock;
			std::deque<job> m_jobs;
			bool m_busy = false;
			int m_busy_y = 0;
			std::vector<staged_tile> m_staged;
			bool m_stop = false;

			void run();
			// false: stopped. stage: the job's group goes on
			bool next_job(job& j, bool& stage);
			void enqueue(job&& j);
			void draw(job& j, bool stage);
			base_tile base_for(const job& j);
			void replay(const job& j, container& target, draw_context& ctx) const;
			void stage_tile(staged_tile&& t);
			void place_tile(const staged_tile& t);
			void place_staged();
	};

	// damage per tile top, tile px; page thread only
	class tile_schedule
	{
		public:
			struct work
			{
					int y = 0;
					bool visible = false;
					// device px
					int distance = 0;
					// tile px
					RECT area = {};
			};

			const tile_geometry& geometry() const { return m_geometry; }

			// separate damage parts per tile; 1 keeps their union
			void set_max_parts(size_t n) { m_max_parts = n < 1 ? 1 : n; }

			void reset(const tile_geometry& g);
			void clear();
			// document device px
			void damage(const RECT& doc);
			void damage_all();
			// end: below the document
			void forget(int keep_lo, int keep_hi, int end);

			bool kept(int y) const { return m_dirty.contains(y); }

			// [lo, hi) is visible; missing() reports drawn tiles the host lacks. Off-screen partial damage waits up to half a
			// second, so animations keep their frame rate.
			std::vector<work> plan(int pre_lo, int pre_hi, int lo, int hi, ULONGLONG now_ms,
			                       const std::function<bool(int y, bool visible)>& missing);
			void drawn(int y, ULONGLONG now_ms);
			// a tile that couldn't be recorded isn't tried again for a while
			bool may_record(int y, ULONGLONG now_ms) const;
			void recorded(int y, bool replayable, ULONGLONG now_ms);

		private:
			tile_geometry m_geometry;
			std::map<int, RECT> m_dirty;
			// empty means the whole tile
			std::map<int, std::vector<RECT>> m_parts;
			size_t m_max_parts = 1;
			std::map<int, ULONGLONG> m_drawn;
			// when recording failed
			std::map<int, ULONGLONG> m_local;

			void add_part(std::vector<RECT>& parts, RECT part) const;
	};
} // namespace yurba::html::render
