#include "text.h"
#include <yurba/html/render/text.h>
#include <algorithm>
#include <cmath>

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

	void paint_text_line(draw_context& ctx, const clip_stack& clips, const html::text_line& line)
	{
		const float half = line.thickness / 2;
		if(!(line.right > line.left) || !(half > 0)) return;

		clips.sync(ctx);
		draw::context& dc = ctx.dc();
		const draw::paint p = draw::paint::of(render::color(line.color));
		if(line.kind == html::text_line::bar)
		{
			dc.fill_rect({line.left, line.y - half, line.right, line.y + half}, p);
			return;
		}

		// the pattern's repeats that show; the line may come from another process, so their number has a limit
		const float period = line.dash + line.gap;
		if(!(period > 0)) return;

		const float first = line.start + std::floor((line.left - line.start) / period) * period;
		const float repeats = std::ceil((line.right - first) / period);
		if(!(repeats > 0 && repeats < 1e5f)) return;

		const int count = static_cast<int>(repeats);
		if(line.kind == html::text_line::dashes)
		{
			for(int i = 0; i < count; i++)
			{
				const float x = first + i * period;
				const draw::rect dash{std::max(x, line.left), line.y - half, std::min(x + line.dash, line.right), line.y + half};
				if(!dash.empty()) dc.fill_rect(dash, p);
			}
			return;
		}

		const float reach = std::abs(line.swing) + line.thickness;
		dc.push_clip({line.left, line.y - reach, line.right, line.y + reach});
		if(line.kind == html::text_line::dots)
		{
			for(int i = 0; i < count; i++)
				dc.fill_ellipse({first + i * period + line.dash / 2, line.y}, half, half, p);
		}
		else
		{
			draw::path wave;
			wave.move_to({first, line.y});
			for(int i = 0; i < count; i++)
			{
				const float x = first + i * period;
				const float middle = x + period / 2;
				wave.cubic_to({middle, line.y + line.swing}, {middle, line.y - line.swing}, {x + period, line.y});
			}
			dc.stroke_path(wave, p, line.thickness);
		}
		dc.pop_clip();
	}
} // namespace yurba::html::render
