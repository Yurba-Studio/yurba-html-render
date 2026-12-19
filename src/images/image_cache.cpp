#include <yurba/html/render/image.h>

namespace yurba::html::render
{
	void image_cache::add_image(const std::string& url, image_ptr image)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_images[url].image = std::move(image);
	}

	image_ptr image_cache::get_image(const std::string& url)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		auto it = m_images.find(url);
		return it != m_images.end() ? it->second.image : nullptr;
	}

	bool image_cache::exists(const std::string& url)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_images.contains(url);
	}

	bool image_cache::reserve(const std::string& url, bool counted)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		auto [it, added] = m_images.try_emplace(url);
		if(counted) it->second.users++;
		return added;
	}

	bool image_cache::release(const std::string& url)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		auto it = m_images.find(url);
		if(it == m_images.end() || it->second.users == 0 || --it->second.users > 0) return false;

		m_images.erase(it);
		return true;
	}

	std::vector<image_ptr> image_cache::all()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		std::vector<image_ptr> out;
		for(const auto& [url, e] : m_images)
		{
			if(e.image) out.push_back(e.image);
		}
		return out;
	}

	void image_cache::drop_bitmaps()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		for(const auto& [url, e] : m_images)
		{
			if(e.image) e.image->drop_bitmap();
		}
	}

	void image_cache::drop_idle_bitmaps(unsigned idle_ms)
	{
		const unsigned long long now = GetTickCount64();
		std::lock_guard<std::mutex> lock(m_mutex);
		for(const auto& [url, e] : m_images)
		{
			if(e.image) e.image->drop_idle_bitmap(now, idle_ms);
		}
	}

	void image_cache::stats(size_t& count, size_t& bytes)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		count = 0;
		bytes = 0;
		for(const auto& [url, e] : m_images)
		{
			if(!e.image) continue;

			count++;
			bytes += e.image->pixel_bytes();
		}
	}
} // namespace yurba::html::render
