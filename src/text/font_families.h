#pragma once
#include <yurba/html/document_container.h>
#include <yurba/html/render/text.h>
#include <functional>

namespace yurba::html::render
{
	// The installed system families of a font-family list with their places, then the standard font: Blink tries each in
	// order before the system fallback. Never empty. web_family(name, place) returns true when @font-face rules serve the family.
	std::vector<font_family_entry> resolve_font_families(font_context& ctx, const std::string& family_list, const std::wstring& fallback,
	                                                     int script, const std::function<bool(const std::string&, int)>& web_family);

	// css-fonts-4 §5.2; several rules can match as unicode-range subsets, later ones first
	std::vector<const html::font_face*> match_font_faces(const html::font_face::vector& faces, const std::string& family, int weight,
	                                                     html::font_style style);
} // namespace yurba::html::render
