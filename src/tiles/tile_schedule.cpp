#include <yurba/html/render/tiles.h>
#include <algorithm>

namespace yurba::html::render
{
	namespace
	{
		// off-screen partial damage waits this long
		constexpr ULONGLONG k_offscreen_wait_ms = 500;
		// and a tile that couldn't be recorded this long
		constexpr ULONGLONG k_record_wait_ms = 2000;

		double area_of(const RECT& r)
		{
			return static_cast<double>(r.right - r.left) * (r.bottom - r.top);
		}
	} // namespace

	void tile_schedule::reset(const tile_geometry& g)
	{
		m_geometry = g;
		clear();
	}

	void tile_schedule::clear()
	{
		m_dirty.clear();
		m_parts.clear();
		m_drawn.clear();
		m_local.clear();
	}

	void tile_schedule::damage(const RECT& doc)
	{
		const RECT full = m_geometry.full();
		for(auto& [y, dirty] : m_dirty)
		{
			RECT local = doc;
			RECT part;
			OffsetRect(&local, -m_geometry.left, -y);
			if(!IntersectRect(&part, &local, &full)) continue;

			const bool was_clean = IsRectEmpty(&dirty) != FALSE;
			UnionRect(&dirty, &dirty, &part);
			if(m_max_parts <= 1) continue;

			auto& parts = m_parts[y];
			if(was_clean) parts.clear();
			if(EqualRect(&dirty, &full))
			{
				parts.clear();
				continue;
			}

			add_part(parts, part);
			if(parts.size() > m_max_parts) parts.assign(1, dirty);
		}
	}

	// merged with the parts whose union wastes little
	void tile_schedule::add_part(std::vector<RECT>& parts, RECT part) const
	{
		for(auto it = parts.begin(); it != parts.end();)
		{
			RECT both;
			UnionRect(&both, &*it, &part);
			if(area_of(both) > (area_of(*it) + area_of(part)) * 1.5 + 4096)
			{
				++it;
				continue;
			}

			// the larger part may now merge with the ones before
			part = both;
			parts.erase(it);
			it = parts.begin();
		}
		parts.push_back(part);
	}

	void tile_schedule::damage_all()
	{
		const RECT full = m_geometry.full();
		for(auto& [y, dirty] : m_dirty)
		{
			dirty = full;
		}
		m_parts.clear();
	}

	void tile_schedule::forget(int keep_lo, int keep_hi, int end)
	{
		std::erase_if(m_dirty,
		              [&](const auto& d)
		              {
						  const int y = d.first;
						  if(y + m_geometry.h > keep_lo && y < keep_hi && y < end) return false;

						  m_drawn.erase(y);
						  m_parts.erase(y);
						  m_local.erase(y);
						  return true;
					  });
	}

	std::vector<tile_schedule::work> tile_schedule::plan(int pre_lo, int pre_hi, int lo, int hi, ULONGLONG now_ms,
	                                                     const std::function<bool(int y, bool visible)>& missing)
	{
		std::vector<work> todo;
		const int height = m_geometry.h;
		if(height <= 0) return todo;

		const RECT full = m_geometry.full();
		for(int y = pre_lo / height * height; y < pre_hi; y += height)
		{
			const bool visible = y + height > lo && y < hi;
			const auto dirty = m_dirty.find(y);
			RECT area = dirty == m_dirty.end() ? full : dirty->second;
			if(IsRectEmpty(&area))
			{
				if(!missing || !missing(y, visible)) continue;
				area = full;
			}
			else if(!visible && !EqualRect(&area, &full))
			{
				const auto last = m_drawn.find(y);
				if(last != m_drawn.end() && now_ms - last->second < k_offscreen_wait_ms) continue;
			}

			int distance = 0;
			if(!visible) distance = y >= hi ? y - hi : lo - (y + height);

			// a missing tile is drawn whole
			const auto parts = m_parts.find(y);
			if(parts != m_parts.end() && parts->second.size() > 1 && !EqualRect(&area, &full) && dirty != m_dirty.end() &&
			   EqualRect(&area, &dirty->second))
			{
				for(const RECT& part : parts->second)
				{
					todo.push_back({y, visible, distance, part});
				}
				continue;
			}
			todo.push_back({y, visible, distance, area});
		}

		std::stable_sort(todo.begin(), todo.end(),
		                 [](const work& a, const work& b) { return a.visible != b.visible ? a.visible : a.distance < b.distance; });
		return todo;
	}

	void tile_schedule::drawn(int y, ULONGLONG now_ms)
	{
		m_dirty[y] = RECT{0, 0, 0, 0};
		m_parts.erase(y);
		m_drawn[y] = now_ms;
	}

	bool tile_schedule::may_record(int y, ULONGLONG now_ms) const
	{
		const auto it = m_local.find(y);
		return it == m_local.end() || now_ms - it->second > k_record_wait_ms;
	}

	void tile_schedule::recorded(int y, bool replayable, ULONGLONG now_ms)
	{
		if(replayable)
			m_local.erase(y);
		else
			m_local[y] = now_ms;
	}
} // namespace yurba::html::render
