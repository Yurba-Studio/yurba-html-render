#include "page_fonts.h"
#include "font_families.h"
#include "web_fonts.h"
#include <yurba/html/codec.h>
#include <yurba/html/font_decoder.h>
#include <algorithm>
#include <atomic>
#include <cmath>

namespace yurba::html::render
{
	namespace
	{
		bool is_italic(const html::font_description& descr)
		{
			return descr.style == html::font_style_italic;
		}

		bool is_underlined(const html::font_description& descr)
		{
			return (descr.decoration_line & html::text_decoration_line_underline) != 0;
		}

		bool is_struck(const html::font_description& descr)
		{
			return (descr.decoration_line & html::text_decoration_line_line_through) != 0;
		}

		// 0: the font's
		float underline_thickness(const html::font_description& descr)
		{
			const html::css_length& thickness = descr.decoration_thickness;
			if(thickness.is_predefined()) return 0;

			const bool percent = thickness.units() == html::css_units_percentage;
			return std::max(1.0f, std::round(percent ? thickness.val() * descr.size.value() / 100 : thickness.val()));
		}

		// tells apart all the fonts that draw or measure differently
		std::string font_key(const html::font_description& descr, const std::vector<font_family_entry>& families,
		                     const std::string& web_key, double device_scale)
		{
			std::string key;
			for(const auto& f : families)
			{
				key += html::codec::wide_to_utf8(f.name) + "@" + std::to_string(f.order) + ",";
			}

			key += "|" + std::to_string(descr.size.value()) + "|" + std::to_string(descr.weight);
			key += is_italic(descr) ? "|i" : "|n";
			if(!descr.variation_settings.empty()) key += "|fv" + descr.variation_settings;
			key += is_struck(descr) ? "s" : "-";
			key += is_underlined(descr) ? "u" : "-";
			key += "|" + std::to_string(descr.letter_spacing.value()) + "|" + std::to_string(descr.word_spacing.value());
			if(descr.stretch != 5 || !descr.features.empty()) key += "|w" + std::to_string(descr.stretch) + "|" + descr.features;

			const float thickness = underline_thickness(descr);
			if(is_underlined(descr) && (thickness > 0 || !std::isnan(descr.underline_offset) || descr.underline_under))
			{
				key += "|ul" + std::to_string(thickness) + "," + std::to_string(descr.underline_offset) + "," +
				       (descr.underline_under ? "u" : "a");
			}

			key += "|" + web_key;
			if(device_scale != 1) key += "|ds" + std::to_string(device_scale);
			return key;
		}

		void describe(const font& f, const html::font_description& descr, html::font_metrics& fm)
		{
			const render::font_metrics& m = f.metrics();
			fm.font_size = descr.size;
			fm.ascent = static_cast<float>(m.ascent);
			fm.descent = static_cast<float>(m.descent);
			fm.height = static_cast<float>(m.height);
			fm.x_height = static_cast<float>(m.x_height);
			fm.ch_width = static_cast<float>(m.ch_width);
			fm.draw_spaces = is_italic(descr) || descr.decoration_line != html::text_decoration_line_none;
			fm.sub_shift = descr.size / 5;
			fm.super_shift = descr.size / 3;
			fm.content_inset_top = static_cast<float>(m.ascent - m.font_ascent);
			fm.content_inset_bottom = static_cast<float>(m.descent - m.font_descent);
		}
	} // namespace

	html::uint_ptr page_fonts::create(const html::font_description& descr, const html::document* doc, double device_scale,
	                                  html::font_metrics* fm)
	{
		web_sources web;
		const auto families = resolve_font_families(*m_fonts, descr.family, html::codec::utf8_to_wide(m_owner.get_default_font_name()),
		                                            descr.script, [&](const std::string& family, int order)
		                                            { return doc && add_web_sources(descr, *doc, family, order, web); });

		font* ret = get_font(descr, web, families, device_scale);
		if(fm) describe(*ret, descr, *fm);
		return reinterpret_cast<html::uint_ptr>(ret);
	}

	bool page_fonts::add_web_sources(const html::font_description& descr, const html::document& doc, const std::string& family, int order,
	                                 web_sources& out)
	{
		const auto faces = match_font_faces(doc.font_faces(), family, descr.weight, descr.style);
		for(const html::font_face* face : faces)
		{
			web_face_request request;
			request.face = *face;
			request.weight = descr.weight;
			request.size = int(descr.size.value());
			request.synthetic_bold = descr.weight >= 600 && face->weight_max < 600 && (descr.synthesis & 1);
			request.synthetic_italic = is_italic(descr) && face->style != html::font_style_italic && (descr.synthesis & 2);
			request.variations = descr.variation_settings;

			// the loader is shared between pages, so URLs are resolved and filtered here
			auto& sources = request.face.src;
			request.face.baseurl.clear();
			for(auto& src : sources)
			{
				if(src.local) continue;

				std::string url;
				m_owner.make_url(src.url.c_str(), face->baseurl.c_str(), url);
				if(!url.empty()) src.url = url;
			}
			std::erase_if(sources, [&](const auto& src) { return !src.local && !m_owner.web_font_allowed(src.url); });

			out.key += std::to_string(order) + ":" + font_face_key(request.face, request.synthetic_bold, request.synthetic_italic) + "#";

			font_source source;
			source.unicode_range = face->unicode_range;
			source.synthetic_bold = request.synthetic_bold;
			source.synthetic_italic = request.synthetic_italic;
			source.order = order;
			source.loader = [weak = std::weak_ptr<font_context>(m_fonts), request = std::move(request)]
			{
				const std::shared_ptr<font_context> fonts = weak.lock();
				return fonts ? load_web_face(fonts, request) : web_face();
			};
			out.fonts.push_back(std::move(source));
		}
		return !faces.empty();
	}

	font* page_fonts::get_font(const html::font_description& descr, const web_sources& web, const std::vector<font_family_entry>& families,
	                           double device_scale)
	{
		std::string key = font_key(descr, families, web.key, device_scale);
		{
			std::lock_guard<std::mutex> lock(m_fonts->cache_lock);
			if(font* cached = m_fonts->acquire(key)) return cached;
		}

		// outside the lock: may download a web font
		const deferral_scope scope;
		// Chrome's font cache keeps the size in hundredths of a px (13.3333px draws at 13.33)
		const float size = std::floor(descr.size.value() * 100 + 1e-3f) / 100;
		const auto stretch = static_cast<DWRITE_FONT_STRETCH>(std::clamp(descr.stretch, 1, 9));

		auto made = std::make_shared<font>(*m_fonts, web.fonts, families, size, descr.weight, is_italic(descr), is_underlined(descr),
		                                   is_struck(descr), stretch, device_scale);
		made->set_letter_spacing(descr.letter_spacing.value());
		made->set_word_spacing(descr.word_spacing.value());
		if(!descr.features.empty()) made->set_features(descr.features);
		made->set_underline(underline_thickness(descr), descr.underline_offset, descr.underline_under);

		// metrics come from the fallback: never share this with a later request for the real font
		if(scope.deferred())
		{
			static std::atomic<uint64_t> deferred_fonts{0};
			key += "|deferred" + std::to_string(++deferred_fonts);
		}

		std::lock_guard<std::mutex> lock(m_fonts->cache_lock);
		return m_fonts->add(key, made);
	}

	void page_fonts::destroy(html::uint_ptr handle)
	{
		const auto* f = reinterpret_cast<const font*>(handle);
		if(!f) return;

		std::lock_guard<std::mutex> lock(m_fonts->cache_lock);
		m_fonts->release(f);
	}

	int page_fonts::web_font_state(const std::string& url)
	{
		std::lock_guard<std::recursive_mutex> lock(m_fonts->web_lock);
		auto it = m_fonts->web_files.find(url);
		if(it == m_fonts->web_files.end()) return 0;
		if(it->second.pending) return 1;
		return it->second.loaded ? 2 : 3;
	}

	// FontFace.load() resolves when the script's fetch has the file, and text measured right after must use it: the engine's own
	// download (deferred after the page's load) may still be running
	void page_fonts::web_font_data(const std::string& url, const std::string& data)
	{
		{
			std::lock_guard<std::recursive_mutex> lock(m_fonts->web_lock);
			auto it = m_fonts->web_files.find(url);
			if(it != m_fonts->web_files.end() && !it->second.pending) return;
		}

		std::string sfnt;
		if(!decode_web_font(data, sfnt)) return;

		std::vector<sfnt::axis> axes = sfnt::get_axes(sfnt);
		std::lock_guard<std::recursive_mutex> lock(m_fonts->web_lock);
		auto& file = m_fonts->web_files[url];
		if(file.loaded && !file.pending) return;

		file.sfnt = std::make_shared<const std::string>(std::move(sfnt));
		file.axes = std::move(axes);
		file.loaded = true;
		file.pending = false;
		m_fonts->web_loads++;
		m_fonts->web_loaded.notify_all();
	}

	bool page_fonts::installed(const std::string& family)
	{
		return m_fonts->is_installed(html::codec::utf8_to_wide(family));
	}
} // namespace yurba::html::render
