#include "svg_page.h"
#include "../tiles/tile_painting.h"
#include <yurba/display/image.h>
#include <yurba/html/codec.h>
#include <yurba/html/font_decoder.h>
#include <yurba/html/render/container.h>
#include <yurba/html/render/image_decoder.h>
#include <yurba/html/string_id.h>
#include <yurba/svg/svg.h>
#include <process.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <map>

namespace yurba::html::render
{
	namespace
	{
		constexpr uint64_t k_max_page_pixels = 100000000;
		// of such images in each other
		constexpr int k_max_depth = 3;
		// as the page threads: layout goes deep
		constexpr unsigned k_stack_size = 16 * 1024 * 1024;

		thread_local int t_depth = 0;

		bool read_data_url(const std::string& url, std::string& mime, std::string& data)
		{
			const size_t comma = url.find(',');
			if(comma == std::string::npos || _strnicmp(url.c_str(), "data:", 5) != 0) return false;

			std::string type = url.substr(5, comma - 5);
			std::transform(type.begin(), type.end(), type.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
			mime = type.substr(0, type.find(';'));

			data = html::codec::percent_decode(std::string_view(url).substr(comma + 1));
			if(!type.ends_with(";base64")) return true;

			std::string bytes;
			if(!html::codec::base64_decode(data, bytes, true)) return false;

			data = std::move(bytes);
			return true;
		}

		bool load_font(const std::string& url, std::string& sfnt)
		{
			std::string mime;
			std::string data;
			return read_data_url(url, mime, data) && html::decode_web_font(data, sfnt);
		}

		class page_container : public container
		{
			public:
				page_container(float width, float height)
					: container(std::make_shared<font_context>(load_font)), m_viewport(0, 0, html::pixel_t(width), html::pixel_t(height))
				{
				}

				image_ptr get_image(const std::string& url) override
				{
					auto [it, added] = m_images.try_emplace(url);
					std::string mime;
					std::string data;
					if(added && read_data_url(url, mime, data)) it->second = decode_image(data, mime, "");
					return it->second;
				}

				// no ClearType: what is behind the image isn't known
				void draw_text(html::uint_ptr hdc, const char* text, html::uint_ptr handle, html::web_color color,
				               const html::position& pos) override
				{
					if(auto* ctx = reinterpret_cast<draw_context*>(hdc)) ctx->opaque_fills.clear();
					container::draw_text(hdc, text, handle, color, pos);
				}

				void get_viewport(html::position& viewport) const override { viewport = m_viewport; }

				void set_caption(const char*) override {}

				void set_base_url(const char*) override {}

				void import_css(std::string& text, const std::string&, std::string&) override { text.clear(); }

				void on_anchor_click(const char*, const html::element::ptr&) override {}

				void set_cursor(const char*) override {}

				void load_image(const char*, const char*, bool) override {}

				void on_mouse_event(const html::element::ptr&, html::mouse_event) override {}

			private:
				html::position m_viewport;
				std::map<std::string, image_ptr> m_images;
		};

		// the file from its first element on: the XML declaration, comments and the doctype come before it
		std::string_view root_text(const std::string& file)
		{
			size_t at = 0;
			while((at = file.find('<', at)) != std::string::npos)
			{
				const bool comment = file.compare(at, 4, "<!--") == 0;
				if(!comment && file.compare(at, 2, "<?") != 0 && file.compare(at, 2, "<!") != 0) return std::string_view(file).substr(at);

				size_t end = std::string::npos;
				if(comment)
				{
					end = file.find("-->", at);
				}
				else
				{
					// a doctype may have declarations in brackets
					end = file.find_first_of("[>", at);
					if(end != std::string::npos && file[end] == '[') end = file.find('>', file.find(']', end));
				}
				if(end == std::string::npos) break;

				at = end + 1;
			}
			return {};
		}

		std::string page_text(const svg_page& page)
		{
			const std::string_view root = root_text(page.file);
			if(root.empty()) return {};

			char size[96];
			snprintf(size, sizeof size, "width: %.3fpx !important; height: %.3fpx !important;", page.width, page.height);

			std::string text = "<!DOCTYPE html><html><head><style>html, body { all: initial !important; display: block !important; }"
							   "body > svg { display: block !important; position: static !important; margin: 0 !important; ";
			text += size;
			text += " }</style></head><body>";
			text += root;
			text += "</body></html>";
			return text;
		}

		bool draw_page(const svg_page& page, uint32_t* pixels, int width, int height)
		{
			html::estring text(page_text(page), html::encoding::utf_8);
			if(text.empty()) return false;
			text.xml = true;

			// drawn at one scale, then fitted if the two sides ask for different ones
			const float scale = std::max(width / page.width, height / page.height);
			const float drawn_width = std::max(1.0f, std::ceil(page.width * scale - 0.01f));
			const float drawn_height = std::max(1.0f, std::ceil(page.height * scale - 0.01f));
			if(static_cast<double>(drawn_width) * drawn_height > static_cast<double>(k_max_page_pixels)) return false;

			const software_drawing software;
			page_container container(page.width, page.height);
			const html::document::ptr doc = html::document::createFromString(text, &container);
			if(!doc) return false;
			doc->render(html::pixel_t(page.width));

			const auto w = static_cast<uint32_t>(drawn_width);
			const auto h = static_cast<uint32_t>(drawn_height);
			const std::unique_ptr<draw::context> dc = drawing_device().new_context();
			draw::bitmap_options options;
			options.target = true;
			const draw::bitmap_ptr bitmap = dc->create_bitmap(w, h, options);
			if(!bitmap) return false;

			auto paint = [&](draw_context& ctx)
			{
				const html::position clip(0, 0, html::pixel_t(page.width), html::pixel_t(page.height));
				doc->draw(reinterpret_cast<html::uint_ptr>(&ctx), 0, 0, &clip);
			};
			const RECT all = {0, 0, static_cast<LONG>(w), static_cast<LONG>(h)};
			if(!paint_tile(*dc, bitmap, nullptr, all, scale, {0, 0, 0, 0}, paint)) return false;

			uint32_t pitch = 0;
			const uint8_t* bits = bitmap->map(pitch);
			if(!bits) return false;

			// a side rounded up by a pixel isn't worth a blur
			const auto to_width = static_cast<uint32_t>(width);
			const auto to_height = static_cast<uint32_t>(height);
			bool done = true;
			if(w > to_width + 1 || h > to_height + 1)
			{
				done = display::scale_image(bits, w, h, pitch, display::pixel_format::pbgra8, to_width, to_height, pixels);
			}
			else
			{
				for(uint32_t y = 0; y < std::min(h, to_height); y++)
				{
					memcpy(pixels + static_cast<size_t>(y) * to_width, bits + static_cast<size_t>(y) * pitch,
					       static_cast<size_t>(std::min(w, to_width)) * 4);
				}
			}
			bitmap->unmap();
			return done;
		}

		struct paint_job
		{
				const svg_page* page = nullptr;
				uint32_t* pixels = nullptr;
				int width = 0;
				int height = 0;
				int depth = 0;
				unsigned tag = 0;
				bool done = false;
		};

		unsigned __stdcall paint_thread(void* param)
		{
			auto& job = *static_cast<paint_job*>(param);
			html::set_thread_tag(job.tag);
			t_depth = job.depth;
			try
			{
				job.done = draw_page(*job.page, job.pixels, job.width, job.height);
			}
			catch(const std::exception&)
			{
			}
			return 0;
		}
	} // namespace

	bool svg_page::needed(yurba::svg::Document& doc)
	{
		doc.updateLayout();
		const auto found = doc.querySelectorAll("foreignObject");
		return std::any_of(found.begin(), found.end(),
		                   [](const yurba::svg::Element& e)
		                   {
							   yurba::svg::Box box;
							   return e.foreignObjectBox(box) && box.w > 0 && box.h > 0 && e.rendered();
						   });
	}

	bool svg_page::paint(uint32_t* pixels, int to_width, int to_height) const
	{
		if(t_depth >= k_max_depth || !(width > 0) || !(height > 0) || to_width <= 0 || to_height <= 0) return false;

		// The engine keeps the state of a layout and its caches per thread, and this may be called in the middle of a page's.
		paint_job job = {this, pixels, to_width, to_height, t_depth + 1, html::thread_tag()};
		const auto thread =
			reinterpret_cast<HANDLE>(_beginthreadex(nullptr, k_stack_size, paint_thread, &job, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
		if(!thread) return false;

		WaitForSingleObject(thread, INFINITE);
		CloseHandle(thread);
		return job.done;
	}
} // namespace yurba::html::render
