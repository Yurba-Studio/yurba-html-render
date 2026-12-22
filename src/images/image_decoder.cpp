#include "svg_image.h"
#include <yurba/display/image.h>
#include <yurba/html/render/image_decoder.h>
#include <algorithm>
#include <cctype>
#include <exception>

namespace yurba::html::render
{
	namespace
	{
		// The first frame as premultiplied BGRA. With into, the pixels go there when the picture has exactly that size; otherwise
		// a new image gets them.
		image_ptr decode_pixels(const std::string& data, uint32_t* into, int into_width, int into_height)
		{
			image_ptr img;

			auto buffer = [&](uint32_t width, uint32_t height) -> void*
			{
				const int w = static_cast<int>(width);
				const int h = static_cast<int>(height);
				if(into) return w == into_width && h == into_height ? into : nullptr;

				img = std::make_shared<image>(w, h);
				return img->pixels();
			};

			return display::decode_image_to(data.data(), data.size(), display::pixel_format::pbgra8, buffer) ? img : nullptr;
		}

		image_ptr decode_bitmap_image(const std::string& data)
		{
			image_ptr img = decode_pixels(data, nullptr, 0, 0);

			// A picture keeps the bytes of its file instead of its pixels: decoded again when the GPU copy has to be made anew.
			// Thumbnails count too (YouTube kept 600 of them, 74 MB); icons and files about as large as their pixels (a BMP) keep
			// the pixels.
			const size_t bytes = img ? static_cast<size_t>(img->width()) * img->height() * 4 : 0;
			if(bytes >= 64 * 64 * 4 && data.size() * 3 < bytes)
			{
				img->set_remake(
					[file = std::make_shared<const std::string>(data)](uint32_t* into, int width, int height)
					{
						try
						{
							decode_pixels(*file, into, width, height);
						}
						catch(const std::exception&)
						{
						}
					});
			}
			return img;
		}

		bool ends_with_nocase(const std::string& text, const std::string& suffix)
		{
			if(text.size() < suffix.size()) return false;

			auto lower = [](char c)
			{
				return std::tolower(static_cast<unsigned char>(c));
			};
			return std::equal(suffix.rbegin(), suffix.rend(), text.rbegin(), [&](char a, char b) { return lower(a) == lower(b); });
		}
	} // namespace

	bool is_svg_image(const std::string& data, const std::string& mime_type, const std::string& url)
	{
		if(mime_type.contains("svg") || url.starts_with("data:image/svg+xml")) return true;
		if(ends_with_nocase(url.substr(0, url.find_first_of("?#")), ".svg")) return true;

		size_t pos = data.starts_with("\xEF\xBB\xBF") ? 3 : 0;
		while(pos < data.size() && std::isspace(static_cast<unsigned char>(data[pos])))
		{
			pos++;
		}
		return pos < data.size() && data[pos] == '<' && data.substr(pos, 1024).contains("<svg");
	}

	image_ptr decode_image(const std::string& data, const std::string& mime_type, const std::string& url)
	{
		if(data.empty()) return nullptr;

		// runs on the thread pool: an exception must not escape
		try
		{
			if(is_svg_image(data, mime_type, url))
			{
				if(image_ptr img = decode_svg(data)) return img;
			}
			return decode_bitmap_image(data);
		}
		catch(const std::exception&)
		{
			return nullptr;
		}
	}
} // namespace yurba::html::render
