#include <yurba/html/render/image.h>
#include <yurba/display/image.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace yurba::html::render
{
	image::image(int width, int height)
		: m_width(std::max(1, width)), m_height(std::max(1, height)), m_pixels(static_cast<size_t>(m_width) * m_height, 0)
	{
	}

	image::image(int width, int height, fill_function fill)
		: m_width(std::max(1, width)), m_height(std::max(1, height)), m_fill(std::move(fill))
	{
	}

	image_ptr image::from_pixels(int width, int height, const void* data, int stride)
	{
		if(width <= 0 || height <= 0 || !data) return nullptr;

		auto ret = std::make_shared<image>(width, height);
		const auto* from = static_cast<const uint8_t*>(data);
		for(int y = 0; y < height; y++)
		{
			memcpy(ret->m_pixels.data() + static_cast<size_t>(y) * width, from + static_cast<size_t>(y) * stride,
			       static_cast<size_t>(width) * 4);
		}
		return ret;
	}

	void image::set_remake(fill_function remake)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		m_remake = std::move(remake);
	}

	uint32_t* image::pixels()
	{
		std::lock_guard<std::mutex> guard(m_lock);
		realize();
		return m_pixels.data();
	}

	void image::realize()
	{
		if(!m_pixels.empty()) return;

		m_pixels.assign(static_cast<size_t>(m_width) * m_height, 0);
		if(m_fill)
		{
			const fill_function fill = std::move(m_fill);
			m_fill = nullptr;
			fill(m_pixels.data(), m_width, m_height);
		}
		else if(m_remake)
		{
			// YURBA_HTML_TEST_NO_REMAKE=1: for the test that a picture is made again at all (it stays blank)
			static const bool blank = getenv("YURBA_HTML_TEST_NO_REMAKE") != nullptr;
			if(!blank) m_remake(m_pixels.data(), m_width, m_height);
		}
	}

	void image::free_pixels()
	{
		// YURBA_HTML_KEEP_PIXELS=1 keeps the copy in memory
		static const bool keep = getenv("YURBA_HTML_KEEP_PIXELS") != nullptr;
		if(m_remake && !keep) pixel_buffer().swap(m_pixels);
	}

	void image::hand_over(void* out)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		realize();
		memcpy(out, m_pixels.data(), m_pixels.size() * sizeof(uint32_t));
		free_pixels();
	}

	void image::mark_dirty()
	{
		std::lock_guard<std::mutex> guard(m_lock);
		m_dirty = true;
		m_version++;
	}

	void image::drop_bitmap()
	{
		std::lock_guard<std::mutex> guard(m_lock);
		m_bitmap.reset();
	}

	void image::drop_idle_bitmap(unsigned long long now_ms, unsigned idle_ms)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		if(m_bitmap && now_ms - m_used_ms >= idle_ms) m_bitmap.reset();
	}

	draw::bitmap_ptr image::bitmap(draw::context& dc)
	{
		// a thread still drawing on a lost device must not replace the new device's bitmap
		draw::device& device = draw::device::get();
		const uint64_t generation = dc.generation();
		if(generation != device.generation()) return nullptr;

		std::lock_guard<std::mutex> guard(m_lock);
		m_used_ms = GetTickCount64();

		const bool usable = m_bitmap && m_generation == generation;
		if(usable && !m_dirty) return m_bitmap;

		realize();

		const UINT max_size = device.max_bitmap_size();
		const bool fits = static_cast<UINT>(m_width) <= max_size && static_cast<UINT>(m_height) <= max_size;
		if(fits && usable && m_bitmap_scale == 1 && !m_pixels.empty() &&
		   m_bitmap->write(0, 0, m_width, m_height, m_pixels.data(), m_width * 4))
		{
			m_dirty = false;
			return m_bitmap;
		}

		float scale = 1;
		const draw::bitmap_ptr made =
			fits ? dc.create_bitmap(m_width, m_height, {}, m_pixels.data(), m_width * 4) : scaled_bitmap(dc, scale);
		if(!made) return nullptr;

		m_bitmap = made;
		m_generation = generation;
		m_dirty = false;
		m_bitmap_scale = scale;
		// the GPU has them now
		free_pixels();
		return m_bitmap;
	}

	// the largest one the device can have, and its scale
	draw::bitmap_ptr image::scaled_bitmap(draw::context& dc, float& scale) const
	{
		const auto max_size = static_cast<float>(draw::device::get().max_bitmap_size());
		scale = std::min(max_size / m_width, max_size / m_height);

		const UINT w = std::max(1u, static_cast<UINT>(m_width * scale));
		const UINT h = std::max(1u, static_cast<UINT>(m_height * scale));
		std::vector<uint32_t> scaled(static_cast<size_t>(w) * h);
		if(!display::scale_image(m_pixels.data(), m_width, m_height, m_width * 4, display::pixel_format::pbgra8, w, h, scaled.data()))
			return nullptr;

		scale = static_cast<float>(w) / m_width;
		return dc.create_bitmap(w, h, {}, scaled.data(), w * 4);
	}

	bool encode_image(const unsigned char* pixels, int width, int height, UINT pitch, bool jpeg, double quality, std::string& out)
	{
		if(width <= 0 || height <= 0) return false;

		return display::encode_image(pixels, static_cast<UINT>(width), static_cast<UINT>(height), pitch, display::pixel_format::pbgra8,
		                             jpeg ? display::image_container::jpeg : display::image_container::png, out,
		                             static_cast<float>(quality));
	}
} // namespace yurba::html::render
