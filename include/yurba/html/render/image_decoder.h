#pragma once
#include <yurba/html/svg_picture.h>
#include <yurba/html/render/image.h>
#include <string>

namespace yurba::html::render
{
	// WIC, or YurbaSVG for SVG; mime_type and url are hints and may be empty. Thread-safe.
	image_ptr decode_image(const std::string& data, const std::string& mime_type, const std::string& url);

	bool is_svg_image(const std::string& data, const std::string& mime_type, const std::string& url);

	// An inline <svg>'s document as an image: drawn as shapes if it can be, else rasterized. Thread-safe.
	image_ptr svg_picture_image(const std::shared_ptr<html::svg_picture>& picture);
	// the picture as scale times as many pixels (for the GPU process, which gets pixels, not the document)
	image_ptr svg_picture_image(const std::shared_ptr<html::svg_picture>& picture, double scale);
} // namespace yurba::html::render
