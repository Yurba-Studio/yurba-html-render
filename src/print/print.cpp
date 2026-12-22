#include <yurba/html/document.h>
#include <yurba/html/render_item.h>
#include <yurba/html/render/draw_context.h>
#include <yurba/html/render/print.h>
#include <algorithm>
#include <cstring>

namespace yurba::html::render::print
{
	namespace
	{
		constexpr size_t k_max_pages = 2000;
		// mm: the header and footer keep this far from the sheet's sides
		constexpr float k_label_margin = 6;

		painter g_painter;

		using atom = std::pair<float, float>;

		// ranges a page break must not cut, document coordinates
		void collect_atoms(const std::shared_ptr<html::render_item>& item, float page_height, std::vector<atom>& atoms)
		{
			if(!item) return;

			const auto& el = item->src_el();
			if(el && (el->is_text() || el->is_replaced()))
			{
				const html::position p = item->get_placement(false);
				const float top = static_cast<float>(p.top());
				const float bottom = static_cast<float>(p.bottom());
				if(bottom > top && bottom - top < page_height * 0.9f) atoms.emplace_back(top, bottom);
				if(el->is_text()) return;
			}

			for(const auto& child : item->children())
			{
				collect_atoms(child, page_height, atoms);
			}
		}

		// the lowest place in the page's bottom half that cuts nothing
		float page_end(float top, float page_height, const std::vector<atom>& atoms)
		{
			float cut = top + page_height;
			for(bool moved = true; moved;)
			{
				moved = false;
				for(const auto& [from, to] : atoms)
				{
					if(from < cut - 0.5f && to > cut + 0.5f && from > top + page_height * 0.5f)
					{
						cut = from;
						moved = true;
					}
				}
			}
			return cut;
		}

		std::vector<float> page_tops(const std::shared_ptr<html::render_item>& root, float doc_height, float page_height)
		{
			std::vector<atom> atoms;
			collect_atoms(root, page_height, atoms);

			std::vector<float> tops = {0};
			while(tops.back() + page_height < doc_height - 0.5f && tops.size() < k_max_pages)
			{
				tops.push_back(page_end(tops.back(), page_height, atoms));
			}
			return tops;
		}

		std::wstring print_date()
		{
			SYSTEMTIME now;
			GetLocalTime(&now);
			wchar_t date[64] = {};
			wchar_t time[64] = {};
			GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &now, nullptr, date, 64, nullptr);
			GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &now, nullptr, time, 64);
			return std::wstring(date) + L", " + time;
		}

		// one line, its end cut with an ellipsis
		ComPtr<IDWriteTextFormat> label_format(IDWriteFactory5& factory, float size)
		{
			ComPtr<IDWriteTextFormat> format;
			if(FAILED(factory.CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
			                                   DWRITE_FONT_STRETCH_NORMAL, size, L"", &format)))
			{
				return nullptr;
			}

			format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

			ComPtr<IDWriteInlineObject> sign;
			factory.CreateEllipsisTrimmingSign(format.Get(), &sign);
			const DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
			format->SetTrimming(&trim, sign.Get());
			return format;
		}

		// a sheet's bitmap: its size, and pixels per mm
		struct sheet
		{
				float k = 0;
				unsigned w = 0;
				unsigned h = 0;
		};

		void draw_labels(draw::context& dc, const layout& l, const sheet& s, const labels& text, size_t index)
		{
			IDWriteFactory5* factory = draw::dwrite_factory();
			// 8 pt
			const float size = 8 / 72.0f * 25.4f * s.k;
			const ComPtr<IDWriteTextFormat> format = factory ? label_format(*factory, size) : nullptr;
			if(!format) return;

			dc.set_text_antialias(draw::text_antialias::grayscale);

			auto line = [&](const std::wstring& label, const draw::rect& box, DWRITE_TEXT_ALIGNMENT align)
			{
				if(label.empty() || box.right <= box.left) return;

				format->SetTextAlignment(align);
				ComPtr<IDWriteTextLayout> made;
				if(SUCCEEDED(factory->CreateTextLayout(label.c_str(), static_cast<UINT32>(label.size()), format.Get(), box.right - box.left,
				                                       box.bottom - box.top, &made)))
				{
					dc.draw_text_layout({box.left, box.top}, made.Get(), draw::paint::of({0, 0, 0, 1}));
				}
			};

			const job& j = l.settings;
			const float left = std::max(j.margin[0], k_label_margin) * s.k;
			const float right = s.w - std::max(j.margin[2], k_label_margin) * s.k;
			const float width = right - left;
			const float header = j.margin[1] * s.k;
			const float footer = j.margin[3] * s.k;

			if(header >= size * 1.8f)
			{
				line(print_date(), {left, 0, left + width * 0.25f, header}, DWRITE_TEXT_ALIGNMENT_LEADING);
				line(text.title, {left + width * 0.27f, 0, right - width * 0.27f, header}, DWRITE_TEXT_ALIGNMENT_CENTER);
			}
			if(footer >= size * 1.8f)
			{
				const float bottom = static_cast<float>(s.h);
				const float top = bottom - footer;
				const std::wstring number = std::to_wstring(index + 1) + L"/" + std::to_wstring(l.tops.size());
				line(text.url, {left, top, left + width * 0.8f, bottom}, DWRITE_TEXT_ALIGNMENT_LEADING);
				line(number, {left + width * 0.82f, top, right, bottom}, DWRITE_TEXT_ALIGNMENT_TRAILING);
			}
		}

		void to_grey(std::vector<unsigned char>& bgra)
		{
			for(size_t i = 0; i + 3 < bgra.size(); i += 4)
			{
				unsigned char* p = &bgra[i];
				const auto grey = static_cast<unsigned char>((p[2] * 77 + p[1] * 150 + p[0] * 29) >> 8);
				p[0] = grey;
				p[1] = grey;
				p[2] = grey;
			}
		}

		bool read_back(draw::context& dc, draw::bitmap& from, const sheet& s, std::vector<unsigned char>& bgra)
		{
			draw::bitmap_options options;
			options.cpu_read = true;
			const draw::bitmap_ptr copy = dc.create_bitmap(s.w, s.h, options);
			const draw::point at = {0, 0};
			if(!copy || !copy->copy_from(&at, from, nullptr)) return false;

			uint32_t pitch = 0;
			const uint8_t* bits = copy->map(pitch);
			if(!bits) return false;

			const size_t row_bytes = static_cast<size_t>(s.w) * 4;
			bgra.resize(row_bytes * s.h);
			for(unsigned row = 0; row < s.h; row++)
			{
				memcpy(&bgra[row_bytes * row], bits + static_cast<size_t>(pitch) * row, row_bytes);
			}
			copy->unmap();
			return true;
		}

		// paint draws the page within area; labels draws over it
		bool draw_here(const sheet& s, const draw::rect& area, float scale, const std::function<void(draw_context&)>& paint,
		               const std::function<void(draw::context&)>& labels, std::vector<unsigned char>& bgra)
		{
			const std::unique_ptr<draw::context> dc = draw::device::get().new_context();
			if(!dc) return false;

			draw::bitmap_options options;
			options.target = true;
			const draw::bitmap_ptr target = dc->create_bitmap(s.w, s.h, options);
			if(!target) return false;

			dc->set_target(target.get());
			dc->begin_draw();
			dc->set_transform({});
			dc->clear({1, 1, 1, 1});
			dc->push_clip(area, true);
			{
				draw_context ctx(*dc, target, scale, area);
				paint(ctx);
			}
			dc->pop_clip();
			dc->set_transform({});
			labels(*dc);

			const bool drawn = dc->end_draw();
			dc->set_target(nullptr);
			return drawn && read_back(*dc, *target, s, bgra);
		}
	} // namespace

	bool job::wanted(int page) const
	{
		return pages.empty() || std::any_of(pages.begin(), pages.end(), [&](const auto& r) { return page >= r.first && page <= r.second; });
	}

	layout begin(html::document* doc, const job& j)
	{
		layout l;
		l.settings = j;
		if(!doc) return l;

		l.css_w = std::max(10.0f, j.content_w()) / 25.4f * 96 / j.zoom;
		l.css_h = std::max(10.0f, j.content_h()) / 25.4f * 96 / j.zoom;

		doc->set_print_economy(!j.backgrounds);
		doc->media_changed();
		doc->render(html::pixel_t(l.css_w));

		l.doc_height = std::max(l.css_h, static_cast<float>(doc->height()));
		l.tops = page_tops(doc->root_render(), l.doc_height, l.css_h);
		return l;
	}

	void end(html::document* doc)
	{
		if(!doc) return;

		doc->set_print_economy(false);
		doc->media_changed();
	}

	void set_painter(painter p)
	{
		g_painter = std::move(p);
	}

	bool draw_sheet(html::document* doc, const layout& l, size_t index, float k, unsigned bw, unsigned bh, const labels& text,
	                std::vector<unsigned char>& bgra)
	{
		if(!doc || index >= l.tops.size() || !bw || !bh) return false;

		const job& j = l.settings;
		const sheet s = {k, bw, bh};
		// sheet px per CSS px
		const float scale = k * 25.4f / 96 * j.zoom;
		const float left = j.margin[0] * k;
		const float top = j.margin[1] * k;
		const float page_top = l.top(index);
		const float page_height = l.bottom(index) - page_top;
		const draw::rect area = {left, top, left + l.css_w * scale, top + page_height * scale};

		const html::position clip(html::pixel_t(left / scale), html::pixel_t(top / scale), html::pixel_t(l.css_w),
		                          html::pixel_t(page_height));
		const html::pixel_t x(left / scale);
		const html::pixel_t y(top / scale - page_top);

		auto draw_text = [&](draw::context& dc)
		{
			if(j.headers) draw_labels(dc, l, s, text, index);
		};

		doc->set_draw_mode(html::document::draw_all);
		if(g_painter)
		{
			const auto list = doc->record(x, y, &clip);
			if(!list || !g_painter(*list, doc->container(), scale, area, bw, bh, bgra)) return false;
			if(bgra.size() != static_cast<size_t>(bw) * bh * 4) return false;

			if(j.headers)
				draw::device::get().paint_pixels(reinterpret_cast<uint32_t*>(bgra.data()), static_cast<int>(bw), static_cast<int>(bh),
				                                 draw_text);
		}
		else
		{
			auto paint = [&](draw_context& ctx)
			{
				doc->draw(reinterpret_cast<html::uint_ptr>(&ctx), x, y, &clip);
			};
			if(!draw_here(s, area, scale, paint, draw_text, bgra)) return false;
		}

		if(!j.color) to_grey(bgra);
		return true;
	}
} // namespace yurba::html::render::print
