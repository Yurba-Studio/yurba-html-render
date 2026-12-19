#include "canvas_set.h"
#include <algorithm>

namespace yurba::html::render
{
	namespace
	{
		// the most pixels read at once from a smaller canvas
		constexpr int64_t k_max_read_pixels = 4096 * 4096;

		// the ops a remote canvas also runs here: its state, for queries and to lay out text
		bool is_state_op(html::canvas_op_code op)
		{
			switch(op)
			{
			case html::canvas_op_save:
			case html::canvas_op_restore:
			case html::canvas_op_set_transform:
			case html::canvas_op_transform:
			case html::canvas_op_begin_path:
			case html::canvas_op_close_path:
			case html::canvas_op_move_to:
			case html::canvas_op_line_to:
			case html::canvas_op_bezier_to:
			case html::canvas_op_quadratic_to:
			case html::canvas_op_arc:
			case html::canvas_op_rect:
			case html::canvas_op_ellipse:
			case html::canvas_op_path_data:
			case html::canvas_op_clip:
			case html::canvas_op_set_line_width:
			case html::canvas_op_set_line_cap:
			case html::canvas_op_set_line_join:
			case html::canvas_op_set_miter_limit:
			case html::canvas_op_set_line_dash:
			case html::canvas_op_set_line_dash_offset:
			case html::canvas_op_set_font:
			case html::canvas_op_set_text_align:
			case html::canvas_op_set_text_baseline:
			case html::canvas_op_set_text_style:
			case html::canvas_op_set_opaque:
			case html::canvas_op_clear:
				return true;
			default:
				return false;
			}
		}
	} // namespace

	void canvas_set::clear()
	{
		if(m_sink)
		{
			for(const auto& [id, c] : m_canvases)
			{
				m_sink->destroy(id);
			}
		}
		m_canvases.clear();
	}

	html::uint_ptr canvas_set::create(int width, int height)
	{
		auto made = std::make_unique<canvas>(m_owner, *this, width, height, m_sink != nullptr);
		if(!made->remote() && !made->ready()) return 0;

		const html::uint_ptr id = m_next++;
		if(made->remote() && !m_sink->create(id, made->width(), made->height())) return 0;

		m_canvases[id] = std::move(made);
		return id;
	}

	void canvas_set::destroy(html::uint_ptr id)
	{
		if(remote_canvas(id)) m_sink->destroy(id);
		m_canvases.erase(id);
	}

	canvas* canvas_set::find(html::uint_ptr id) const
	{
		auto it = m_canvases.find(id);
		return it != m_canvases.end() ? it->second.get() : nullptr;
	}

	canvas* canvas_set::remote_canvas(html::uint_ptr id) const
	{
		canvas* c = find(id);
		return c && c->remote() && m_sink ? c : nullptr;
	}

	void canvas_set::run(html::uint_ptr id, const html::canvas_call& call)
	{
		canvas* c = find(id);
		if(!c) return;

		if(!c->remote())
		{
			c->run(call);
			return;
		}

		if(call.op == html::canvas_op_fill_text || call.op == html::canvas_op_stroke_text)
		{
			canvas::text_line line;
			glyph_text glyphs;
			if(m_sink && c->lay_out_text(call, line, glyphs))
				m_sink->text(id, line.fill, glyphs, line.left, line.baseline, line.scale, line.width, line.ascent, line.descent);
			return;
		}

		if(m_sink) m_sink->op(id, call);
		if(is_state_op(call.op)) c->run(call);
	}

	bool canvas_set::read(html::uint_ptr id, int x, int y, int width, int height, std::vector<unsigned char>& pixels)
	{
		canvas* c = find(id);
		if(!c || width <= 0 || height <= 0) return false;

		// the size comes from script: capped before allocating
		const int64_t own = static_cast<int64_t>(c->width()) * c->height();
		if(static_cast<int64_t>(width) * height > std::max(own, k_max_read_pixels)) return false;

		if(c->remote()) return m_sink && m_sink->read(id, x, y, width, height, pixels);
		return c->read(x, y, width, height, pixels);
	}

	bool canvas_set::write(html::uint_ptr id, int x, int y, int width, int height, const unsigned char* pixels)
	{
		canvas* c = find(id);
		if(!c || width <= 0 || height <= 0 || !pixels) return false;

		if(c->remote()) return m_sink && m_sink->write(id, x, y, width, height, pixels);
		return c->write(x, y, width, height, pixels);
	}

	std::shared_ptr<void> canvas_set::share(html::uint_ptr id, int width, int height)
	{
		return remote_canvas(id) ? m_sink->share(id, width, height) : nullptr;
	}

	bool canvas_set::take(html::uint_ptr id, const std::shared_ptr<void>& copy)
	{
		return copy && remote_canvas(id) && m_sink->take(id, copy);
	}

	void canvas_set::renew(html::uint_ptr id)
	{
		if(!m_sink) return;

		for(const auto& [canvas_id, c] : m_canvases)
		{
			if((id && canvas_id != id) || !c->remote()) continue;

			m_sink->destroy(canvas_id);
			m_sink->create(canvas_id, c->width(), c->height());
		}
	}
} // namespace yurba::html::render
