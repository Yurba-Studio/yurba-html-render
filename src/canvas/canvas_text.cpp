#include "canvas.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace yurba::html::render
{
	std::string canvas::font_state::features() const
	{
		std::map<std::string, int> on;
		// 1: optimizeSpeed
		if(rendering == 1)
		{
			on["kern"] = 0;
			on["liga"] = 0;
			on["clig"] = 0;
		}
		else if(rendering >= 2)
		{
			on["kern"] = 1;
			on["liga"] = 1;
		}

		if(kerning == 1)
			on["kern"] = 1;
		else if(kerning == 2)
			on["kern"] = 0;

		// font-variant-caps, from normal and small-caps on
		static const std::vector<const char*> by_caps[] = {{}, {"smcp"}, {"smcp", "c2sc"}, {"pcap"}, {"pcap", "c2pc"}, {"unic"}, {"titl"}};
		for(const char* feature : by_caps[std::clamp(caps, 0, 6)])
		{
			on[feature] = 1;
		}

		// css-text: no optional ligatures with letter-spacing
		if(letter_spacing != 0)
		{
			on["liga"] = 0;
			on["clig"] = 0;
		}

		std::string out;
		for(const auto& [name, value] : on)
		{
			if(!out.empty()) out += ',';
			out += name + "=" + std::to_string(value);
		}
		return out;
	}

	std::string canvas::font_state::key() const
	{
		return family + "|" + std::to_string(size) + "|" + std::to_string(weight) + "|" + (italic ? "i" : "n") + "|" +
		       std::to_string(letter_spacing) + "|" + std::to_string(word_spacing) + "|" + std::to_string(stretch) + "|" + features() +
		       "|" + lang;
	}

	double canvas::text_state::left_offset(double width) const
	{
		switch(align)
		{
		case 0: // start
			return rtl ? width : 0;
		case 1: // end
			return rtl ? 0 : width;
		case 3: // right
			return width;
		case 4: // center
			return width / 2;
		default: // left
			return 0;
		}
	}

	double canvas::text_state::baseline_offset(const render::font_metrics& m) const
	{
		switch(baseline)
		{
		case 1: // top of the em box
			return m.em_ascent;
		case 2: // middle of the em box
			return (m.em_ascent - m.em_descent) / 2;
		case 3: // bottom of the em box
			return -m.em_descent;
		case 4: // hanging: 80% of the ascent
			return m.font_ascent * 0.8;
		case 5: // ideographic: bottom of the glyphs
			return -m.font_descent;
		default: // alphabetic
			return 0;
		}
	}

	void canvas::set_font(const html::canvas_call& call)
	{
		const double* n = call.num;
		font_state& f = m_state.font;
		f.size = n[0];
		f.weight = static_cast<int>(n[1]);
		f.italic = n[2] != 0;
		f.family = call.text;
		if(call.count > 3) f.stretch = std::clamp(static_cast<int>(n[3]), 1, 9);
		if(call.count > 4) f.caps = std::clamp(static_cast<int>(n[4]), 0, 6);
	}

	void canvas::set_text_style(const html::canvas_call& call)
	{
		if(call.count < 7) return;

		const double* n = call.num;
		font_state& f = m_state.font;
		f.letter_spacing = std::isfinite(n[0]) ? n[0] : 0;
		f.word_spacing = std::isfinite(n[1]) ? n[1] : 0;
		f.kerning = std::clamp(static_cast<int>(n[2]), 0, 2);
		f.stretch = std::clamp(static_cast<int>(n[3]), 1, 9);
		f.caps = std::clamp(static_cast<int>(n[4]), 0, 6);
		f.rendering = std::clamp(static_cast<int>(n[5]), 0, 3);
		f.lang = call.text;
		m_state.text.rtl = n[6] == 1;
	}

	render::font* canvas::font_for(const html::document* doc)
	{
		if(!doc) doc = m_font_doc;
		if(!m_font || doc != m_font_doc || m_state.font != m_font_state)
		{
			m_font_state = m_state.font;
			make_font(doc);
		}
		return reinterpret_cast<render::font*>(m_font);
	}

	// for m_font_state, unless it is the same font after all
	void canvas::make_font(const html::document* doc)
	{
		const font_state& f = m_font_state;
		std::string key = f.key();
		if(m_font && key == m_font_key && doc == m_font_doc) return;

		if(m_font) m_owner.delete_font(m_font);

		html::font_description descr;
		descr.family = f.family;
		descr.size = html::pixel_t(static_cast<float>(f.size));
		descr.weight = f.weight;
		descr.style = f.italic ? html::font_style_italic : html::font_style_normal;
		descr.letter_spacing = html::pixel_t(static_cast<float>(f.letter_spacing));
		descr.word_spacing = html::pixel_t(static_cast<float>(f.word_spacing));
		descr.stretch = f.stretch;
		descr.features = f.features();
		if(!f.lang.empty() && f.lang != "inherit") descr.script = html::font_script_of_lang(f.lang.c_str());

		html::font_metrics metrics;
		m_font = m_owner.create_canvas_font(descr, doc, &metrics);
		m_font_key = std::move(key);
		m_font_doc = doc;
	}

	canvas::text_line canvas::place_text(const html::canvas_call& call, render::font& font) const
	{
		const double* n = call.num;
		const render::font_metrics& m = font.metrics();

		text_line line;
		line.fill = call.op == html::canvas_op_fill_text;
		line.width = font.text_width(call.text.c_str());

		// maxWidth
		if(call.count > 2 && line.width > n[2] && line.width > 0)
		{
			line.scale = n[2] / line.width;
			line.width = n[2];
		}

		line.left = n[0] - m_state.text.left_offset(line.width);
		line.baseline = n[1] + m_state.text.baseline_offset(m);
		line.ascent = m.font_ascent;
		line.descent = m.font_descent;
		return line;
	}

	void canvas::draw_text(const html::canvas_call& call)
	{
		render::font* font = font_for(call.doc);
		if(!font || !begin()) return;

		const text_line line = place_text(call, *font);
		draw_line(
			line, [&](draw::context& dc, const draw::paint& brush, const draw::color& solid)
			{ font->draw(dc, brush, line.left, line.baseline, call.text.c_str(), solid); },
			[&] { return font->outline(line.left, line.baseline, call.text.c_str()); });
	}

	bool canvas::lay_out_text(const html::canvas_call& call, text_line& line, glyph_text& glyphs)
	{
		render::font* font = font_for(call.doc);
		if(!font) return false;

		line = place_text(call, *font);
		font->glyphs(call.text.c_str(), glyphs);
		return true;
	}

	void canvas::draw_glyphs(const glyph_text& glyphs, const text_line& line)
	{
		if(!begin()) return;

		draw_line(
			line, [&](draw::context& dc, const draw::paint& brush, const draw::color& solid)
			{ glyphs.draw(dc, brush, line.left, line.baseline, solid); }, [&] { return glyphs.outline(line.left, line.baseline); });
	}

	void canvas::draw_line(const text_line& line, const glyph_painter& draw_text, const outline_maker& outline)
	{
		auto f = [](double v)
		{
			return static_cast<float>(v);
		};

		const draw::matrix saved = m_state.transform;
		if(line.scale != 1)
		{
			m_state.transform = draw::matrix::translation(f(-line.left), 0) * draw::matrix::scale(f(line.scale), 1) *
			                    draw::matrix::translation(f(line.left), 0) * saved;
		}

		const double room = line.ascent + line.descent + m_state.line_width + 2;
		const draw::rect area = m_state.transform.bounds(
			{f(line.left - room), f(line.baseline - room - line.ascent), f(line.left + line.width + room), f(line.baseline + room)});

		if(line.fill)
		{
			const draw::paint brush = brush_of(m_state.fill, &area);
			const draw::color solid = render::color(solid_color(m_state.fill), f(m_state.alpha));
			draw([&](draw::context& dc) { draw_text(dc, brush, solid); });
		}
		else if(const auto geometry = outline())
		{
			const draw::paint brush = brush_of(m_state.stroke, &area);
			const draw::stroke style = stroke_style();
			draw([&](draw::context& dc) { dc.stroke_path(*geometry, brush, f(m_state.line_width), &style); });
		}

		m_state.transform = saved;
		m_dc->set_transform(saved);
	}

	double canvas::text_width(const std::string& text)
	{
		render::font* font = font_for(nullptr);
		return font ? font->text_width(text.c_str()) : 0;
	}

	// the TextMetrics fields in declaration order
	bool canvas::measure_text(const html::canvas_call& call, std::vector<double>& out)
	{
		render::font* font = font_for(call.doc);
		if(!font) return false;

		double left = 0;
		double top = 0;
		double right = 0;
		double bottom = 0;
		if(!font->ink_bounds(call.text.c_str(), left, top, right, bottom))
		{
			left = 0;
			top = 0;
			right = 0;
			bottom = 0;
		}

		const render::font_metrics& m = font->metrics();
		const double width = font->text_width(call.text.c_str());
		const double x = m_state.text.left_offset(width);
		const double y = m_state.text.baseline_offset(m);
		out = {width,
		       x - left,
		       right - x,
		       -top - y,
		       bottom + y,
		       m.font_ascent - y,
		       m.font_descent + y,
		       m.em_ascent - y,
		       m.em_descent + y,
		       m.font_ascent * 0.8 - y,
		       -y,
		       -m.font_descent - y};
		return true;
	}
} // namespace yurba::html::render
