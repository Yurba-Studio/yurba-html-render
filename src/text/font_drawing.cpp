#include <yurba/html/render/text.h>
#include <algorithm>
#include <cmath>

namespace yurba::html::render
{
	namespace
	{
		thread_local bool t_glyph_fonts = false;

		draw::glyph_run run_of(IDWriteFontFace* face, bool color, float em, UINT8 bidi, const std::vector<UINT16>& glyphs,
		                       const std::vector<float>& advances, const std::vector<DWRITE_GLYPH_OFFSET>& offsets)
		{
			draw::glyph_run run;
			run.face = face;
			run.color = color;
			run.em = em;
			run.bidi_level = bidi;
			run.count = static_cast<uint32_t>(glyphs.size());
			run.glyphs = glyphs.data();
			run.advances = advances.data();
			run.offsets = reinterpret_cast<const draw::glyph_offset*>(offsets.data());
			return run;
		}

		// a right-to-left run is drawn from its right end
		draw::point run_origin(double pen, double y, UINT8 bidi, float width)
		{
			return {static_cast<float>((bidi & 1) ? pen + width : pen), static_cast<float>(y)};
		}

		std::optional<draw::path> group_of(std::vector<draw::path>& parts)
		{
			if(parts.empty()) return std::nullopt;
			if(parts.size() == 1) return parts[0];
			return draw::path::from_group(parts, draw::fill_rule::nonzero);
		}
	} // namespace

	void text_lines::draw(draw::context& dc, const draw::paint& p, double x, double y, float width) const
	{
		if(!(width > 0)) return;

		const float left = static_cast<float>(x);
		const float right = static_cast<float>(x + width);
		if(underline)
		{
			const float thick = thickness > 0 ? thickness : static_cast<float>(underline_thickness);
			float top = static_cast<float>(y + underline_position) - thick / 2;
			if(!std::isnan(offset))
				top = static_cast<float>(y + (under ? descent : 0)) + offset;
			else if(under)
				top = static_cast<float>(y + descent);
			dc.fill_rect({left, top, right, top + thick}, p);
		}

		if(strikeout)
		{
			const float top = static_cast<float>(y - strike_position - strike_thickness / 2);
			dc.fill_rect({left, top, right, top + static_cast<float>(strike_thickness)}, p);
		}
	}

	text_lines font::lines() const
	{
		text_lines l;
		l.underline = m_underline;
		l.strikeout = m_strikeout;
		l.under = m_underline_under;
		l.thickness = m_underline_thickness;
		l.offset = m_underline_offset;
		l.underline_position = m_metrics.underline_position;
		l.underline_thickness = m_metrics.underline_thickness;
		l.strike_position = m_metrics.strike_position;
		l.strike_thickness = m_metrics.strike_thickness;
		l.descent = m_metrics.descent;
		return l;
	}

	void font::draw(draw::context& dc, const draw::paint& p, double x, double y, const char* utf8, const draw::color& color)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		const shaped& s = get_shaped(utf8);

		// from the text's start, then added to x, as glyph_text::draw does, so both round alike
		double run_x = 0;
		for(const auto& r : s.runs)
		{
			const double pen = x + run_x;
			run_x += r.width;
			if(r.glyphs.empty()) continue;

			dc.draw_glyphs(run_origin(pen, y, r.bidi_level, r.width),
			               run_of(r.fc->font_face.Get(), r.fc->color, m_size, r.bidi_level, r.glyphs, r.advances, r.offsets), p, color);
		}
		lines().draw(dc, p, x, y, s.width);
	}

	std::optional<draw::path> font::outline(double x, double y, const char* utf8)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		const shaped& s = get_shaped(utf8);

		std::vector<draw::path> parts;
		double pen = x;
		for(const auto& r : s.runs)
		{
			if(!r.glyphs.empty())
			{
				auto part =
					draw::glyph_outline(run_of(r.fc->font_face.Get(), r.fc->color, m_size, r.bidi_level, r.glyphs, r.advances, r.offsets),
				                        run_origin(pen, y, r.bidi_level, r.width));
				if(part) parts.push_back(std::move(*part));
			}
			pen += r.width;
		}
		return group_of(parts);
	}

	void font::glyphs(const char* utf8, glyph_text& out)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		const shaped& s = get_shaped(utf8 ? utf8 : "");

		out.descent = m_metrics.descent;
		out.width = s.width;
		out.lines = lines();
		out.runs.clear();
		out.runs.reserve(s.runs.size());

		double pen = 0;
		for(const auto& r : s.runs)
		{
			if(!r.glyphs.empty())
			{
				glyph_run_data d;
				d.face = r.fc->font_face;
				d.color = r.fc->color;
				d.em = m_size;
				d.bidi = r.bidi_level;
				d.x = pen;
				d.width = r.width;
				d.glyphs = r.glyphs;
				d.advances = r.advances;
				d.offsets = r.offsets;
				out.runs.push_back(std::move(d));
			}
			pen += r.width;
		}
	}

	bool font::ink_bounds(const char* utf8, double& left, double& top, double& right, double& bottom)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		const shaped& s = get_shaped(utf8);

		bool any = false;
		double pen = 0;
		for(const auto& r : s.runs)
		{
			const double start = pen;
			pen += r.width;

			const UINT32 count = static_cast<UINT32>(r.glyphs.size());
			std::vector<DWRITE_GLYPH_METRICS> metrics(count);
			if(!count || FAILED(r.fc->font_face->GetDesignGlyphMetrics(r.glyphs.data(), count, metrics.data(), FALSE))) continue;

			const double scale = m_size / std::max<double>(1, r.fc->metrics.designUnitsPerEm);
			const bool rtl = (r.bidi_level & 1) != 0;
			double x = rtl ? start + r.width : start;
			for(UINT32 g = 0; g < count; g++)
			{
				const DWRITE_GLYPH_METRICS& m = metrics[g];
				const double origin = (rtl ? x - r.advances[g] : x) + r.offsets[g].advanceOffset;
				const double rise = r.offsets[g].ascenderOffset;
				const double glyph_left = origin + m.leftSideBearing * scale;
				const double glyph_right = origin + (static_cast<double>(m.advanceWidth) - m.rightSideBearing) * scale;
				const double glyph_top = -(static_cast<double>(m.verticalOriginY) - m.topSideBearing) * scale - rise;
				const double glyph_bottom = (static_cast<double>(m.advanceHeight) - m.bottomSideBearing - m.verticalOriginY) * scale - rise;
				x = rtl ? x - r.advances[g] : x + r.advances[g];
				if(glyph_right <= glyph_left || glyph_bottom <= glyph_top) continue;

				left = any ? std::min(left, glyph_left) : glyph_left;
				top = any ? std::min(top, glyph_top) : glyph_top;
				right = any ? std::max(right, glyph_right) : glyph_right;
				bottom = any ? std::max(bottom, glyph_bottom) : glyph_bottom;
				any = true;
			}
		}
		return any;
	}

	void glyph_text::draw(draw::context& dc, const draw::paint& p, double x, double y, const draw::color& color) const
	{
		for(const auto& r : runs)
		{
			if(r.glyphs.empty() || !r.face) continue;

			dc.draw_glyphs(run_origin(x + r.x, y, r.bidi, r.width),
			               run_of(r.face.Get(), r.color, r.em, r.bidi, r.glyphs, r.advances, r.offsets), p, color);
		}
		lines.draw(dc, p, x, y, width);
	}

	std::optional<draw::path> glyph_text::outline(double x, double y) const
	{
		std::vector<draw::path> parts;
		for(const auto& r : runs)
		{
			if(r.glyphs.empty() || !r.face) continue;

			auto part = draw::glyph_outline(run_of(r.face.Get(), r.color, r.em, r.bidi, r.glyphs, r.advances, r.offsets),
			                                run_origin(x + r.x, y, r.bidi, r.width));
			if(part) parts.push_back(std::move(*part));
		}
		return group_of(parts);
	}

	glyph_fonts_scope::glyph_fonts_scope() : m_before(t_glyph_fonts)
	{
		t_glyph_fonts = true;
	}

	glyph_fonts_scope::~glyph_fonts_scope()
	{
		t_glyph_fonts = m_before;
	}

	bool glyph_fonts_scope::active()
	{
		return t_glyph_fonts;
	}
} // namespace yurba::html::render
