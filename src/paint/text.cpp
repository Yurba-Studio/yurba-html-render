#include "text.h"
#include <yurba/html/render/text.h>

namespace yurba::html::render
{
	namespace
	{
		// ClearType needs an opaque target; groups and rounded clips aren't
		bool can_use_cleartype(const draw_context& ctx, const html::position& pos)
		{
			if(ctx.targets.size() != 1) return false;

			for(const auto& p : ctx.pushed)
			{
				if(p.layer) return false;
			}
			if(ctx.opaque()) return true;

			// transparent root: only over an opaque fill
			const draw::matrix m = ctx.target_matrix(ctx.world);
			return m.axis_aligned() && ctx.over_opaque_fill(m.bounds(render::rect(pos)));
		}
	} // namespace

	void paint_text(draw_context& ctx, const clip_stack& clips, const char* text, html::uint_ptr font, const html::web_color& color,
	                const html::position& pos, bool lcd)
	{
		clips.sync(ctx);

		const bool cleartype = lcd && can_use_cleartype(ctx, pos);
		ctx.dc().set_text_antialias(cleartype ? draw::text_antialias::cleartype : draw::text_antialias::grayscale);

		const draw::color c = render::color(color);
		const double x = (float) pos.left();
		const double bottom = (float) pos.bottom();

		if(glyph_fonts_scope::active())
		{
			const auto* glyphs = reinterpret_cast<const glyph_text*>(font);
			glyphs->draw(ctx.dc(), draw::paint::of(c), x, bottom - glyphs->descent, c);
		}
		else
		{
			auto* f = reinterpret_cast<render::font*>(font);
			f->draw(ctx.dc(), draw::paint::of(c), x, bottom - f->metrics().descent, text, c);
		}
	}

	void paint_text_stroke(draw_context& ctx, const clip_stack& clips, const char* text, html::uint_ptr font, const html::web_color& color,
	                       float width, const html::position& pos)
	{
		// the same baseline as paint_text()
		const double x = (float) pos.left();
		const double bottom = (float) pos.bottom();

		std::optional<draw::path> outline;
		if(glyph_fonts_scope::active())
		{
			const auto* glyphs = reinterpret_cast<const glyph_text*>(font);
			outline = glyphs->outline(x, bottom - glyphs->descent);
		}
		else
		{
			auto* f = reinterpret_cast<render::font*>(font);
			outline = f->outline(x, bottom - f->metrics().descent, text);
		}
		if(!outline) return;

		clips.sync(ctx);
		ctx.dc().stroke_path(*outline, draw::paint::of(render::color(color)), width);
	}
} // namespace yurba::html::render
