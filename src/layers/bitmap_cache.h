#pragma once
#include <yurba/html/render/draw_context.h>

// Shared by the caches of drawn bitmaps: maps whose entries have bitmap, w, h, used (GetTickCount64) and generation.
namespace yurba::html::render
{
	template<class Map>
	uint64_t cached_pixels(const Map& cache)
	{
		uint64_t ret = 0;
		for(const auto& e : cache)
		{
			if(e.second.bitmap) ret += static_cast<uint64_t>(e.second.w) * e.second.h;
		}
		return ret;
	}

	// drops the least recently used bitmaps until pixels more fit into the budget; false if they never do
	template<class Map>
	bool make_room(Map& cache, uint64_t pixels, uint64_t budget)
	{
		uint64_t total = cached_pixels(cache);

		while(total + pixels > budget)
		{
			auto oldest = cache.end();
			for(auto it = cache.begin(); it != cache.end(); ++it)
			{
				if(it->second.bitmap && (oldest == cache.end() || it->second.used < oldest->second.used)) oldest = it;
			}
			if(oldest == cache.end()) return false;

			total -= static_cast<uint64_t>(oldest->second.w) * oldest->second.h;
			oldest->second.bitmap.reset();
		}

		return true;
	}

	// forgets entries not used for idle_ms, and those of a lost device
	template<class Map>
	void trim_cache(Map& cache, ULONGLONG idle_ms)
	{
		const ULONGLONG now = GetTickCount64();
		const uint64_t generation = draw::device::get().generation();

		std::erase_if(cache, [&](const auto& e)
		              { return now - e.second.used > idle_ms || (e.second.bitmap && e.second.generation != generation); });
	}
} // namespace yurba::html::render
