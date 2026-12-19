#pragma once
#include <yurba/html.h>
#include <string>

namespace yurba::html::render
{
	// a CSS system color as "#RRGGBB"; empty for another name
	std::string system_color(const std::string& name);

	// dark theme, animations, high contrast
	void read_system_media(html::media_features& media);

	// text-transform in the user's language
	std::string transformed_text(const std::string& text, html::text_transform transform);
} // namespace yurba::html::render
