#include "svg_image.h"
#include "svg_page.h"
#include <yurba/html/render/image_decoder.h>
#include <yurba/svg/draw.h>
#include <yurba/svg/svg.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iterator>
#include <list>
#include <mutex>
#include <optional>

namespace yurba::html::render
{
	namespace
	{
		constexpr double k_max_image_side = 4096;
		constexpr uint64_t k_max_rendered_pixels = 100000000;
		// of the bitmaps an image keeps
		constexpr size_t k_max_kept_sizes = 8;
		constexpr size_t k_max_kept_bytes = 32 * 1024 * 1024;

		// YurbaSVG bitmaps are premultiplied BGRA in memory too
		image_ptr image_of_bitmap(const yurba::svg::Bitmap& bitmap)
		{
			if(bitmap.isNull()) return nullptr;
			return image::from_pixels(bitmap.width(), bitmap.height(), bitmap.data(), bitmap.stride());
		}

		struct svg_image : vector_source
		{
				// an inline <svg>'s document is the element's too, under the element's lock (html::svg_picture)
				std::shared_ptr<yurba::svg::Document> doc;
				std::shared_ptr<std::mutex> doc_lock;
				// a file with HTML in it: drawn instead of the document
				std::optional<svg_page> page;
				std::mutex lock;
				// most recently used first
				std::list<image_ptr> kept;
				// the document as drawing commands, if it is drawn; its size in the commands' units
				std::shared_ptr<const yurba::svg::record::List> record;
				float record_width = 0;
				float record_height = 0;

				bool can_draw() const override { return record != nullptr; }

				const yurba::svg::record::List* recorded(float& width, float& height) const override;
				void draw(draw::context& dc, const draw::rect& dst, const draw::matrix& target) override;
				image_ptr render(int width, int height) override;
				void fill(uint32_t* pixels, int width, int height);
				void trim();
		};

		const yurba::svg::record::List* svg_image::recorded(float& width, float& height) const
		{
			width = record_width;
			height = record_height;
			return record.get();
		}

		void svg_image::draw(draw::context& dc, const draw::rect& dst, const draw::matrix& target)
		{
			if(!record || !(record_width > 0) || !(record_height > 0)) return;

			const draw::matrix fit = draw::matrix::scale(dst.width() / record_width, dst.height() / record_height);
			yurba::svg::drawList(dc, *record, fit * draw::matrix::translation(dst.left, dst.top) * target, record_width, record_height);
		}

		image_ptr svg_image::render(int width, int height)
		{
			std::lock_guard<std::mutex> guard(lock);
			auto same =
				std::find_if(kept.begin(), kept.end(), [&](const image_ptr& i) { return i->width() == width && i->height() == height; });

			if(same != kept.end())
			{
				kept.splice(kept.begin(), kept, same);
				return kept.front();
			}

			if(width <= 0 || height <= 0 || static_cast<uint64_t>(width) * height > k_max_rendered_pixels) return nullptr;

			image_ptr img;
			if(page)
			{
				img = std::make_shared<image>(width, height);
				if(!page->paint(img->pixels(), width, height)) img = nullptr;
			}

			try
			{
				std::lock_guard<std::mutex> doc_guard(*doc_lock);
				if(!img) img = image_of_bitmap(yurba::svg::renderToBitmap(*doc, width, height));
			}
			catch(const std::exception&)
			{
				return nullptr;
			}
			if(!img) return nullptr;

			kept.push_front(img);
			trim();
			return img;
		}

		// the newest one always stays
		void svg_image::trim()
		{
			size_t bytes = 0;
			for(auto it = kept.begin(); it != kept.end();)
			{
				bytes += static_cast<size_t>((*it)->width()) * (*it)->height() * 4;
				const auto place = static_cast<size_t>(std::distance(kept.begin(), it));
				if(place > 0 && (bytes > k_max_kept_bytes || place >= k_max_kept_sizes))
					it = kept.erase(it);
				else
					++it;
			}
		}

		void svg_image::fill(uint32_t* pixels, int width, int height)
		{
			std::lock_guard<std::mutex> guard(lock);
			if(page && page->paint(pixels, width, height)) return;

			std::lock_guard<std::mutex> doc_guard(*doc_lock);
			try
			{
				const yurba::svg::Bitmap bitmap = yurba::svg::renderToBitmap(*doc, width, height);
				if(bitmap.isNull() || bitmap.width() != width || bitmap.height() != height) return;

				for(int y = 0; y < height; y++)
				{
					memcpy(pixels + static_cast<size_t>(y) * width, bitmap.data() + static_cast<size_t>(y) * bitmap.stride(),
					       static_cast<size_t>(width) * 4);
				}
			}
			catch(const std::exception&)
			{
			}
		}

		// maps the file for good; the library unmaps it
		void add_font_file(const std::string& path, bool bold, bool italic)
		{
			HANDLE file = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
			if(file == INVALID_HANDLE_VALUE) return;

			LARGE_INTEGER size{};
			HANDLE mapping = nullptr;
			if(GetFileSizeEx(file, &size) && size.QuadPart > 0) mapping = CreateFileMappingA(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
			CloseHandle(file);
			if(!mapping) return;

			void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
			CloseHandle(mapping);
			if(!view) return;

			yurba::svg::addFontFaceFromData(
				"", bold, italic, view, static_cast<size_t>(size.QuadPart), [](void* p) { UnmapViewOfFile(p); }, view);
		}

		// YurbaSVG's default font (the empty family) for SVG text
		void add_default_fonts()
		{
			static std::once_flag once;
			std::call_once(once,
			               []
			               {
							   char dir[MAX_PATH];
							   if(!GetWindowsDirectoryA(dir, MAX_PATH)) return;

							   const std::string fonts = std::string(dir) + "\\Fonts\\";
							   add_font_file(fonts + "arial.ttf", false, false);
							   add_font_file(fonts + "arialbd.ttf", true, false);
							   add_font_file(fonts + "ariali.ttf", false, true);
							   add_font_file(fonts + "arialbi.ttf", true, true);
						   });
		}

		// a var() in a text: where it ends (past its bracket) and its first comma outside nested brackets (npos: none)
		struct var_call
		{
				size_t end = 0;
				size_t comma = std::string::npos;
		};

		// start: after "var("; none if this is no function in an attribute or a declaration
		std::optional<var_call> parse_var(const std::string& data, size_t start)
		{
			var_call ret;
			int depth = 1;
			for(size_t i = start; i < data.size(); i++)
			{
				const char c = data[i];
				if(c == '(')
					depth++;
				else if(c == ')')
					depth--;
				else if(c == ',' && depth == 1 && ret.comma == std::string::npos)
					ret.comma = i;
				else if(c == '"' || c == '<' || c == '>')
					return std::nullopt;

				if(depth == 0)
				{
					ret.end = i + 1;
					return ret;
				}
			}
			return std::nullopt;
		}

		std::string trimmed(std::string text)
		{
			auto space = [](char c)
			{
				return isspace(static_cast<unsigned char>(c)) != 0;
			};

			while(!text.empty() && space(text.back()))
			{
				text.pop_back();
			}
			while(!text.empty() && space(text.front()))
			{
				text.erase(0, 1);
			}
			return text;
		}

		bool is_name_char(char c)
		{
			return isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_';
		}

		// An SVG file drawn as an image has no page to take custom properties from, so var(--name, fallback) is its fallback, as
		// in Chrome. Figma writes fill="var(--fill-0, white)": the icons in simplydepo.com's footer were black. A property the
		// file sets itself is left for the SVG library. depth: of fallbacks in each other.
		std::string resolve_vars(const std::string& data, int depth = 0)
		{
			constexpr int k_max_depth = 32;
			if(depth >= k_max_depth || !data.contains("var(")) return data;

			std::string out;
			out.reserve(data.size());
			for(size_t i = 0; i < data.size();)
			{
				const size_t at = data.find("var(", i);
				if(at == std::string::npos)
				{
					out.append(data, i);
					break;
				}

				const size_t start = at + 4;
				const auto call = at > 0 && is_name_char(data[at - 1]) ? std::nullopt : parse_var(data, start);
				if(!call)
				{
					out.append(data, i, start - i);
					i = start;
					continue;
				}

				const size_t name_end = call->comma == std::string::npos ? call->end - 1 : call->comma;
				const std::string name = trimmed(data.substr(start, name_end - start));
				if(!name.starts_with("--") || data.contains(name + ":") || data.contains(name + " :"))
				{
					out.append(data, i, call->end - i);
				}
				else
				{
					out.append(data, i, at - i);
					if(call->comma != std::string::npos)
						out += resolve_vars(data.substr(call->comma + 1, call->end - 1 - call->comma - 1), depth + 1);
				}
				i = call->end;
			}
			return out;
		}

		// with YURBA_HTML_SVG=raster every SVG is a bitmap
		bool drawing_enabled()
		{
			static const bool on = []
			{
				const char* v = getenv("YURBA_HTML_SVG");
				return !v || strcmp(v, "raster") != 0;
			}();
			return on;
		}

		// the document's shapes; null if there are too many to draw each time
		std::shared_ptr<const yurba::svg::record::List> record_of(yurba::svg::Document& doc)
		{
			if(!drawing_enabled() || !(doc.width() > 0) || !(doc.height() > 0)) return nullptr;

			try
			{
				std::shared_ptr<const yurba::svg::record::List> record = doc.record();
				if(record && yurba::svg::isDrawable(*record)) return record;
			}
			catch(const std::exception&)
			{
			}
			return nullptr;
		}

		// Drawn as shapes unless there are too many: then there is no bitmap, unless something asks for the pixels (a repeated
		// background, a border image, a canvas). The document is not used without doc_lock.
		image_ptr image_of_document(std::shared_ptr<yurba::svg::Document> doc, std::shared_ptr<std::mutex> doc_lock, double width,
		                            double height, bool ratio_only, std::optional<svg_page> page)
		{
			const int w = static_cast<int>(width);
			const int h = static_cast<int>(height);

			auto vector = std::make_shared<svg_image>();
			vector->doc = std::move(doc);
			vector->doc_lock = std::move(doc_lock);
			vector->page = std::move(page);

			image_ptr img;
			if(!vector->page)
			{
				std::lock_guard<std::mutex> guard(*vector->doc_lock);
				vector->record = record_of(*vector->doc);
				if(vector->record)
				{
					vector->record_width = vector->doc->width();
					vector->record_height = vector->doc->height();
				}
				else
				{
					img = image_of_bitmap(yurba::svg::renderToBitmap(*vector->doc, w, h));
					if(!img) return nullptr;
				}
			}

			// the image owns the vector source, so the pointer lives as long as the function
			if(!img)
			{
				img = std::make_shared<image>(w, h, [source = vector.get()](uint32_t* pixels, int width, int height)
				                              { source->fill(pixels, width, height); });
			}
			img->vector = std::move(vector);
			img->ratio_only = ratio_only;
			return img;
		}

		// within the largest size an image gets
		image_ptr fitted_image(std::shared_ptr<yurba::svg::Document> doc, std::shared_ptr<std::mutex> doc_lock, double width, double height,
		                       bool ratio_only, std::optional<svg_page> page = {})
		{
			const double fit = std::min(1.0, k_max_image_side / std::max({1.0, width, height}));
			return image_of_document(std::move(doc), std::move(doc_lock), std::max(1.0, std::round(width * fit)),
			                         std::max(1.0, std::round(height * fit)), ratio_only, std::move(page));
		}
	} // namespace

	image_ptr decode_svg(const std::string& data)
	{
		add_default_fonts();

		std::shared_ptr<yurba::svg::Document> doc = yurba::svg::Document::loadFromData(resolve_vars(data));
		if(!doc) return nullptr;

		double width = doc->width();
		double height = doc->height();

		const auto root = doc->documentElement();
		auto relative = [&](const char* name)
		{
			const std::string value = root.getAttribute(name);
			return value.empty() || value.contains('%');
		};

		// relative or missing width and height: 300x150 fitted to the viewBox ratio
		bool ratio_only = false;
		if(relative("width") && relative("height"))
		{
			ratio_only = width > 0 && height > 0 && !root.getAttribute("viewBox").empty();
			const double ratio = ratio_only ? width / height : 2.0;
			width = 300;
			height = 300 / ratio;
			if(height > 150)
			{
				height = 150;
				width = 150 * ratio;
			}
		}
		if(width <= 0 || height <= 0)
		{
			width = 300;
			height = 150;
		}

		std::optional<svg_page> page;
		if(data.contains("foreignObject") && svg_page::needed(*doc))
			page = svg_page{data, static_cast<float>(width), static_cast<float>(height)};

		return fitted_image(std::move(doc), std::make_shared<std::mutex>(), width, height, ratio_only, std::move(page));
	}

	image_ptr svg_picture_image(const std::shared_ptr<html::svg_picture>& picture)
	{
		return svg_picture_image(picture, 1);
	}

	image_ptr svg_picture_image(const std::shared_ptr<html::svg_picture>& picture, double scale)
	{
		if(!picture || !picture->doc || !(scale > 0)) return nullptr;

		add_default_fonts();
		return fitted_image(picture->doc, picture->lock, picture->width * scale, picture->height * scale, false);
	}
} // namespace yurba::html::render
