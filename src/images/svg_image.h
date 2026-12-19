#pragma once
#include <yurba/html/render/image.h>
#include <string>

namespace yurba::html::render
{
	// an SVG file as an image; null if it is no SVG
	image_ptr decode_svg(const std::string& data);
} // namespace yurba::html::render
