#include <yurba/html/render/text.h>
#include <yurba/html/string_id.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>

namespace yurba::html::render
{
	font::font(font_context& ctx, const std::vector<font_source>& web_fonts, const std::vector<font_family_entry>& families, float size,
	           int weight, bool italic, bool underline, bool strikeout, DWRITE_FONT_STRETCH stretch, double device_scale)
		: m_ctx(ctx),
		  m_family(families.empty() ? std::wstring(L"Times New Roman") : families[0].name),
		  m_size(size),
		  m_device_scale(device_scale > 0 ? device_scale : 1),
		  m_weight(static_cast<DWRITE_FONT_WEIGHT>(std::clamp(weight, 1, 999))),
		  m_style(italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL),
		  m_stretch(stretch),
		  m_underline(underline),
		  m_strikeout(strikeout),
		  m_primary_order(families.empty() ? INT_MAX : families[0].order)
	{
		m_primary = ctx.system_face(m_family, m_weight, m_style, m_stretch);
		for(const wchar_t* name : {L"Times New Roman", L"Arial", L"Segoe UI"})
		{
			if(m_primary) break;

			m_family = name;
			m_primary = ctx.system_face(name, m_weight, m_style, m_stretch);
		}

		for(size_t i = 1; i < families.size(); i++)
		{
			if(families[i].name == m_family) continue;

			system_entry e;
			e.order = families[i].order;
			e.name = families[i].name;
			m_more.push_back(std::move(e));
		}

		for(const auto& src : web_fonts)
		{
			web_entry e;
			e.src = src;
			m_web.push_back(std::move(e));
		}

		load_metrics();
	}

	font::~font() = default;

	void font::set_features(const std::string& features)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		m_features.clear();

		for(size_t pos = 0; pos < features.size();)
		{
			const size_t end = std::min(features.find(',', pos), features.size());
			const std::string item = features.substr(pos, end - pos);
			pos = end + 1;
			if(item.find('=') != 4) continue;

			DWRITE_FONT_FEATURE f;
			f.nameTag = static_cast<DWRITE_FONT_FEATURE_TAG>(DWRITE_MAKE_OPENTYPE_TAG(item[0], item[1], item[2], item[3]));
			f.parameter = static_cast<UINT32>(std::strtoul(item.c_str() + 5, nullptr, 10));
			m_features.push_back(f);
		}

		// any feature list turns DirectWrite kerning off
		const bool has_kern =
			std::any_of(m_features.begin(), m_features.end(), [](const auto& f) { return f.nameTag == DWRITE_FONT_FEATURE_TAG_KERNING; });
		if(!m_features.empty() && !has_kern) m_features.push_back({DWRITE_FONT_FEATURE_TAG_KERNING, 1});

		m_shaped.clear();
		m_widths.clear();
	}

	void font::cache_stats(size_t& entries, size_t& bytes)
	{
		std::lock_guard<std::mutex> lock(m_lock);
		entries = m_shaped.size() + m_widths.size();
		bytes = 0;
		for(const auto& s : m_shaped)
		{
			bytes += sizeof(s) + 16 + s.first.capacity() + s.second.runs.capacity() * sizeof(run);
			for(const auto& r : s.second.runs)
			{
				bytes += r.glyphs.capacity() * sizeof(UINT16) + r.advances.capacity() * sizeof(float) +
				         r.offsets.capacity() * sizeof(DWRITE_GLYPH_OFFSET);
			}
		}
		for(const auto& w : m_widths)
		{
			bytes += sizeof(w) + 16 + (w.first.capacity() > 15 ? w.first.capacity() : 0);
		}
	}

	face* font::web_face_at(size_t index)
	{
		web_entry& e = m_web[index];
		if(!e.tried)
		{
			web_face loaded = e.src.loader ? e.src.loader() : web_face();
			// still downloading: the next use asks again
			if(loaded.deferred) return nullptr;

			e.tried = true;
			e.loaded = std::move(loaded);
			e.src.loader = nullptr;
		}
		return e.loaded.face.get();
	}

	bool font::primary_has(UINT32 ch) const
	{
		UINT16 glyph = 0;
		return m_primary && SUCCEEDED(m_primary->font_face->GetGlyphIndices(&ch, 1, &glyph)) && glyph;
	}

	// css-fonts-4 first available font: the first web font with a space before the system font, else the system font
	face* font::metrics_face()
	{
		for(size_t i = 0; i < m_web.size() && m_web[i].src.order < m_primary_order; i++)
		{
			if(!m_web[i].covers(' ')) continue;
			if(face* fc = web_face_at(i)) return fc;
		}

		if(!m_web.empty() && m_web[0].src.order < m_primary_order)
		{
			if(face* fc = web_face_at(0)) return fc;
		}
		return m_primary.get();
	}

	void font::load_metrics()
	{
		const face* fc = metrics_face();
		if(!fc)
		{
			load_guessed_metrics();
			return;
		}

		const DWRITE_FONT_METRICS1& dm = fc->metrics;
		const double scale = m_size / std::max<double>(1, dm.designUnitsPerEm);
		rounded_extent(dm, m_metrics.ascent, m_metrics.descent, &m_metrics.font_ascent, &m_metrics.font_descent);
		m_metrics.height = m_metrics.ascent + m_metrics.descent;
		load_em_box(*fc);

		m_metrics.x_height = dm.xHeight ? dm.xHeight * scale : m_size * 0.5;
		m_metrics.ch_width = m_size * 0.5;

		const UINT32 zero = '0';
		UINT16 glyph = 0;
		DWRITE_GLYPH_METRICS gm{};
		if(SUCCEEDED(fc->font_face->GetGlyphIndices(&zero, 1, &glyph)) && glyph &&
		   SUCCEEDED(fc->font_face->GetDesignGlyphMetrics(&glyph, 1, &gm, FALSE)))
		{
			m_metrics.ch_width = gm.advanceWidth * scale;
		}

		m_metrics.underline_position = -dm.underlinePosition * scale;
		m_metrics.underline_thickness = std::max(1.0, dm.underlineThickness * scale);
		m_metrics.strike_position = dm.strikethroughPosition * scale;
		m_metrics.strike_thickness = std::max(1.0, dm.strikethroughThickness * scale);
	}

	// without any face
	void font::load_guessed_metrics()
	{
		const double ds = m_device_scale;
		m_metrics.ascent = std::round(m_size * ds * 0.9) / ds;
		m_metrics.descent = std::round(m_size * ds * 0.25) / ds;
		m_metrics.height = m_metrics.ascent + m_metrics.descent;
		m_metrics.x_height = m_size * 0.5;
		m_metrics.ch_width = m_size * 0.5;
		m_metrics.font_ascent = m_metrics.ascent;
		m_metrics.font_descent = m_metrics.descent;
		m_metrics.em_ascent = m_size * 0.8;
		m_metrics.em_descent = m_size * 0.2;
	}

	// from the OS/2 table's typographic metrics; the ascent is rounded to 1/64 px
	void font::load_em_box(const face& fc)
	{
		double ascent = m_metrics.font_ascent;
		double height = m_metrics.font_ascent + m_metrics.font_descent;

		const void* table = nullptr;
		UINT32 bytes = 0;
		void* table_context = nullptr;
		BOOL exists = FALSE;
		if(SUCCEEDED(fc.font_face->TryGetFontTable(DWRITE_MAKE_OPENTYPE_TAG('O', 'S', '/', '2'), &table, &bytes, &table_context, &exists)))
		{
			if(exists && table && bytes >= 72)
			{
				const auto* p = static_cast<const unsigned char*>(table);
				const int typo_ascent = static_cast<int16_t>((p[68] << 8) | p[69]);
				const int typo_descent = -static_cast<int16_t>((p[70] << 8) | p[71]);
				if(typo_ascent >= 0 && typo_ascent + typo_descent > 0)
				{
					ascent = typo_ascent;
					height = typo_ascent + typo_descent;
				}
			}
			fc.font_face->ReleaseFontTable(table_context);
		}

		if(height > 0 && ascent >= 0 && ascent <= height)
		{
			m_metrics.em_ascent = std::round(ascent * m_size / height * 64) / 64;
			m_metrics.em_descent = std::round(m_size * 64) / 64 - m_metrics.em_ascent;
		}
	}

	void font::rounded_extent(const DWRITE_FONT_METRICS1& dm, double& ascent, double& descent, double* font_ascent,
	                          double* font_descent) const
	{
		// Rounded separately, as Chrome does (Arial 16px: 14 + 3 + 1 = 18). Chrome makes the font at the zoomed size, so at a
		// device scale of 1.25 Arial 40px is 50 device px: 45 + 11 + 2 = 58, 46.4 CSS px.
		const double ds = m_device_scale;
		const double scale = m_size * ds / std::max<double>(1, dm.designUnitsPerEm);
		const long asc = std::lround(dm.ascent * scale);
		const long desc = std::lround(dm.descent * scale);
		const long gap = std::lround(dm.lineGap * scale);

		// the line gap's upper half is floored in device px (Blink's leading split)
		ascent = static_cast<double>(asc + gap / 2) / ds;
		descent = static_cast<double>(desc + (gap - gap / 2)) / ds;
		if(font_ascent) *font_ascent = asc / ds;
		if(font_descent) *font_descent = desc / ds;
	}

	double font::text_width(const char* utf8)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		if(m_provisional) drop_provisional();

		auto it = m_widths.find(utf8);
		if(it != m_widths.end()) return it->second;

		const float w = get_shaped(utf8).width;
		if(m_widths.size() > 50000) m_widths.clear();

		// see get_shaped
		html::long_lived_scope long_lived;
		m_widths.emplace(utf8, w);
		return w;
	}

	// true when ASCII text has a character the primary font lacks (a symbol font's letters, DEL): Chrome's line height then
	// counts the fallback font too; control characters count as had
	bool font::ascii_falls_back(const char* utf8)
	{
		if(!m_primary) return true;

		if(!m_ascii_known)
		{
			m_ascii_known = true;
			UINT32 codes[95];
			UINT16 glyphs[95] = {};
			for(UINT32 i = 0; i < 95; i++)
			{
				codes[i] = 0x20 + i;
			}

			if(SUCCEEDED(m_primary->font_face->GetGlyphIndices(codes, 95, glyphs)))
			{
				for(UINT32 i = 0; i < 95; i++)
				{
					if(glyphs[i]) m_ascii_have[codes[i] >> 6] |= 1ull << (codes[i] & 63);
				}
			}
		}

		for(const auto* p = reinterpret_cast<const unsigned char*>(utf8); *p; p++)
		{
			if(*p >= 0x20 && !((m_ascii_have[*p >> 6] >> (*p & 63)) & 1)) return true;
		}
		return false;
	}

	bool font::used_extent(const char* utf8, double& ascent, double& descent)
	{
		std::lock_guard<std::mutex> guard(m_lock);

		// ASCII the primary font has needs no fallback (with web fonts in the list it's theirs)
		bool ascii = true;
		for(const auto* p = reinterpret_cast<const unsigned char*>(utf8); *p && ascii; p++)
		{
			ascii = *p < 0x80;
		}
		if(ascii && (!m_web.empty() || !ascii_falls_back(utf8))) return false;

		const shaped& s = get_shaped(utf8);
		ascent = m_metrics.ascent;
		descent = m_metrics.descent;
		for(const auto& r : s.runs)
		{
			if(!r.fc || r.fc == m_primary.get() || r.glyphs.empty()) continue;

			// rounded as load_metrics rounds the primary font's
			double run_ascent = 0;
			double run_descent = 0;
			rounded_extent(r.fc->metrics, run_ascent, run_descent);
			ascent = std::max(ascent, run_ascent);
			descent = std::max(descent, run_descent);
		}
		return ascent > m_metrics.ascent || descent > m_metrics.descent;
	}
} // namespace yurba::html::render
