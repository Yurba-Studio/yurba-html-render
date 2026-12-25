#pragma once
#include <cstdint>
#include <string>

namespace yurba::svg
{
	class Document;
}

namespace yurba::html::render
{
	// An SVG file with HTML in it (<foreignObject>). YurbaSVG has no HTML, so the file is laid out and drawn as a page, in
	// memory. As in any picture, scripts don't run and only data: URLs load.
	struct svg_page
	{
			std::string file;
			// CSS px
			float width = 0;
			float height = 0;

			// a drawn <foreignObject>
			static bool needed(yurba::svg::Document& doc);

			// Fills width x height zeroed pixels (premultiplied BGRA); false: it could not be drawn. Any thread: the page lives on
			// one of its own.
			bool paint(uint32_t* pixels, int width, int height) const;
	};
} // namespace yurba::html::render
