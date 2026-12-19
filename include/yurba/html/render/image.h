#pragma once
#include <yurba/html/render/base.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

namespace yurba::svg::record
{
	struct List;
}

namespace yurba::html::render
{
	class image;
	using image_ptr = std::shared_ptr<image>;

	struct vector_source
	{
			virtual ~vector_source() = default;

			// device px
			virtual image_ptr render(int width, int height) = 0;

			// The image as shapes of the device context itself, with no bitmap: can_draw() says if draw() will, and draw() fills
			// dst, a rectangle in the space that `target` takes to the target. The device context keeps its clips and layers and
			// loses its transform.
			virtual bool can_draw() const { return false; }

			// what draw() draws and its size in its own units, for another process to draw; null: none
			virtual const yurba::svg::record::List* recorded(float& /*width*/, float& /*height*/) const { return nullptr; }

			virtual void draw(draw::context& /*dc*/, const draw::rect& /*dst*/, const draw::matrix& /*target*/) {}
	};

	// large blocks from the OS: freed on another thread, heap memory would stay with the idle decoding thread
	template<class T>
	struct pixel_allocator
	{
			using value_type = T;

			static constexpr size_t system_min = 256 * 1024;

			pixel_allocator() = default;

			template<class U>
			pixel_allocator(const pixel_allocator<U>&)
			{
			}

			T* allocate(size_t n)
			{
				const size_t bytes = n * sizeof(T);
				if(bytes < system_min) return static_cast<T*>(::operator new(bytes));

				void* p = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
				if(!p) throw std::bad_alloc();
				return static_cast<T*>(p);
			}

			void deallocate(T* p, size_t n)
			{
				if(n * sizeof(T) < system_min)
					::operator delete(p);
				else
					VirtualFree(p, 0, MEM_RELEASE);
			}

			template<class U>
			bool operator==(const pixel_allocator<U>&) const
			{
				return true;
			}
	};

	// premultiplied BGRA plus a GPU copy made on first draw; shared across threads
	class image
	{
		public:
			using fill_function = std::function<void(uint32_t* pixels, int width, int height)>;

			image(int width, int height);
			// An image whose pixels are made when something first asks for them: fill gets the zeroed buffer. A vector image that
			// is drawn as shapes (vector_source::draw) never needs them.
			image(int width, int height, fill_function fill);
			static image_ptr from_pixels(int width, int height, const void* data, int stride);

			// The pixels can be made again by remake at any time (a picture decoded once more from its file's bytes): they are
			// then freed once the GPU has its copy, and made again when the GPU copy is needed and gone (a hidden tab's, one not
			// drawn for a while, a lost device). A page of photographs kept every one of them twice.
			void set_remake(fill_function remake);

			int width() const { return m_width; }

			int height() const { return m_height; }

			uint32_t* pixels();

			const uint32_t* pixels() const { return const_cast<image*>(this)->pixels(); }

			// 0 while the pixels are not made
			size_t pixel_bytes() const { return m_pixels.size() * sizeof(uint32_t); }

			// Copies the pixels (width x height x 4 bytes) for another process to draw, and frees them if they can be made again:
			// that process has the copy that is drawn.
			void hand_over(void* out);

			void mark_dirty();

			// changes with mark_dirty(): a copy made elsewhere (the GPU process) is old when this differs
			uint64_t version() const { return m_version.load(); }

			// null if dc's device is lost; too large ones are scaled down by bitmap_scale()
			draw::bitmap_ptr bitmap(draw::context& dc);

			float bitmap_scale() const { return m_bitmap_scale; }

			// frees the GPU copy (hidden tabs); the next bitmap() makes it again
			void drop_bitmap();
			// the same for a copy no bitmap() call asked for in the last idle_ms (GetTickCount64 time): the tiles drawn with it
			// stay, and an image scrolled away or on a page that stands still needs none
			void drop_idle_bitmap(unsigned long long now_ms, unsigned idle_ms);

			std::shared_ptr<vector_source> vector;
			// an SVG with a viewBox and no width or height of its own: width() and height() only keep its ratio
			bool ratio_only = false;

		private:
			using pixel_buffer = std::vector<uint32_t, pixel_allocator<uint32_t>>;

			int m_width;
			int m_height;
			fill_function m_fill;
			fill_function m_remake;
			pixel_buffer m_pixels;
			std::mutex m_lock;
			draw::bitmap_ptr m_bitmap;
			uint64_t m_generation = 0;
			std::atomic<uint64_t> m_version{1};
			bool m_dirty = true;
			float m_bitmap_scale = 1;
			// GetTickCount64 of the last bitmap()
			unsigned long long m_used_ms = 0;

			// all with m_lock held
			void realize();
			// only those that can be made again
			void free_pixels();
			draw::bitmap_ptr scaled_bitmap(draw::context& dc, float& scale) const;
	};

	// images by URL; thread-safe
	class image_cache
	{
		public:
			void add_image(const std::string& url, image_ptr image);
			image_ptr get_image(const std::string& url);
			bool exists(const std::string& url);

			// false if the URL was already there. release() undoes a counted call (data: URLs); data: URLs loaded for CSS are
			// never released, so their count never drops to 0.
			bool reserve(const std::string& url, bool counted = false);
			// true if that was the last user and the image is gone
			bool release(const std::string& url);

			std::vector<image_ptr> all();
			void drop_bitmaps();
			void drop_idle_bitmaps(unsigned idle_ms);
			void stats(size_t& count, size_t& bytes);

		private:
			struct entry
			{
					image_ptr image;
					// counted reserve() calls not yet released
					size_t users = 0;
			};

			std::mutex m_mutex;
			std::map<std::string, entry> m_images;
	};
} // namespace yurba::html::render
