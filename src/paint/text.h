#pragma once
#include "../layers/clip_stack.h"

namespace yurba::html::render
{
	// font: a font, or a glyph_text inside a glyph_fonts_scope. The text's box is pos.
	void paint_text(draw_context& ctx, const clip_stack& clips, const char* text, html::uint_ptr font, const html::web_color& color,
	                const html::position& pos, bool lcd);
	void paint_text_stroke(draw_context& ctx, const clip_stack& clips, const char* text, html::uint_ptr font, const html::web_color& color,
	                       float width, const html::position& pos);
	void paint_text_line(draw_context& ctx, const clip_stack& clips, const html::text_line& line);
} // namespace yurba::html::render
