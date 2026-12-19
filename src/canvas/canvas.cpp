#include "canvas.h"
#include "../layers/filters.h"
#include <yurba/html/css_parser.h>
#include <algorithm>
#include <cmath>

namespace yurba::html::render
{
	namespace
	{
		double filter_px(const html::css_length& len, double font_size)
		{
			switch(len.units())
			{
			case html::css_units_em:
				return len.val() * font_size;
			case html::css_units_rem:
				return len.val() * 16;
			case html::css_units_pt:
				return len.val() * 4 / 3;
			case html::css_units_pc:
				return len.val() * 16;
			case html::css_units_in:
				return len.val() * 96;
			case html::css_units_cm:
				return len.val() * 96 / 2.54;
			case html::css_units_mm:
				return len.val() * 96 / 25.4;
			case html::css_units_q:
				return len.val() * 96 / 101.6;
			default:
				return len.val();
			}
		}

		double finite(double v)
		{
			return std::isfinite(v) ? v : 0;
		}
	} // namespace

	canvas::canvas(container& owner, canvas_set& others, int width, int height, bool remote)
		: m_owner(owner), m_others(others), m_width(std::max(1, width)), m_height(std::max(1, height)), m_remote(remote)
	{
	}

	canvas::~canvas()
	{
		end();
		if(m_font) m_owner.delete_font(m_font);
	}

	draw::color canvas::clear_color() const
	{
		return {0, 0, 0, m_opaque ? 1.0f : 0.0f};
	}

	bool canvas::ready()
	{
		if(m_remote) return false;

		draw::device& device = draw::device::get();
		if(m_dc && m_bitmap && m_generation == device.generation()) return true;

		m_open = false;
		m_pushed_clips = 0;
		m_bitmap.reset();
		m_scratch.reset();
		m_dc.reset();
		m_dc = device.new_context();
		if(!m_dc) return false;

		// the context's own: older if the device was lost meanwhile
		m_generation = m_dc->generation();

		draw::bitmap_options options;
		options.target = true;
		m_bitmap = m_dc->create_bitmap(m_width, m_height, options);
		if(!m_bitmap) return false;

		m_dc->set_target(m_bitmap.get());
		m_dc->set_text_antialias(m_opaque ? draw::text_antialias::cleartype : draw::text_antialias::grayscale);
		m_dc->begin_draw();
		m_dc->clear(clear_color());
		m_dc->end_draw();
		return true;
	}

	bool canvas::begin()
	{
		if(!ready()) return false;

		m_changed = true;
		if(!m_open)
		{
			m_dc->set_target(m_bitmap.get());
			m_dc->begin_draw();
			m_open = true;
		}
		push_clips();
		return true;
	}

	void canvas::end()
	{
		if(!m_open || !m_dc) return;

		pop_clips(0);
		m_dc->end_draw();
		m_open = false;
	}

	void canvas::push_clips()
	{
		for(; m_pushed_clips < m_clips.size(); m_pushed_clips++)
		{
			// An opaque canvas draws its text with ClearType, which needs the pixels below: in a layer that starts empty no
			// text was drawn at all (a PDF whose text is clipped was shown as white pages).
			draw::layer l;
			l.mask = &m_clips[m_pushed_clips];
			l.from_background = m_opaque;
			m_dc->set_transform({});
			m_dc->push_layer(l);
		}
		m_dc->set_transform(m_state.transform);
	}

	void canvas::pop_clips(size_t keep)
	{
		for(; m_pushed_clips > keep; m_pushed_clips--)
		{
			m_dc->pop_layer();
		}
	}

	void canvas::run(const html::canvas_call& call)
	{
		const double* n = call.num;
		switch(call.op)
		{
		case html::canvas_op_save:
			save();
			break;
		case html::canvas_op_restore:
			restore();
			break;
		case html::canvas_op_set_transform:
			m_state.transform = numbers_matrix(n);
			break;
		case html::canvas_op_transform:
			m_state.transform = numbers_matrix(n) * m_state.transform;
			break;
		case html::canvas_op_set_global_alpha:
			m_state.alpha = std::clamp(n[0], 0.0, 1.0);
			break;
		case html::canvas_op_set_composite:
			m_state.composite = static_cast<int>(n[0]);
			break;
		case html::canvas_op_set_shadow:
			set_shadow(call);
			break;
		case html::canvas_op_set_filter:
			set_filter(call.text);
			break;
		case html::canvas_op_set_smoothing:
			m_state.smoothing = n[0] != 0;
			if(call.count > 1) m_state.quality = std::clamp(static_cast<int>(n[1]), 0, 2);
			break;
		case html::canvas_op_set_opaque:
			set_opaque(n[0] != 0);
			break;

		case html::canvas_op_begin_path:
			m_path = canvas_path();
			break;
		case html::canvas_op_close_path:
		case html::canvas_op_move_to:
		case html::canvas_op_line_to:
		case html::canvas_op_bezier_to:
		case html::canvas_op_quadratic_to:
		case html::canvas_op_arc:
		case html::canvas_op_ellipse:
		case html::canvas_op_rect:
			m_path.add(call.op, n, m_state.transform);
			break;
		case html::canvas_op_path_data:
			if(n[0] == 1) m_other_path = canvas_path();
			(n[0] == 1 ? m_other_path : m_path).add_data(call.data, m_state.transform);
			break;
		case html::canvas_op_clip:
			clip(call);
			break;

		case html::canvas_op_set_fill_color:
			set_color(m_state.fill, call.text);
			break;
		case html::canvas_op_set_stroke_color:
			set_color(m_state.stroke, call.text);
			break;
		case html::canvas_op_set_fill_gradient:
			set_gradient(m_state.fill, call);
			break;
		case html::canvas_op_set_stroke_gradient:
			set_gradient(m_state.stroke, call);
			break;
		case html::canvas_op_create_linear:
		case html::canvas_op_create_radial:
		case html::canvas_op_create_conic:
			create_gradient(call);
			break;
		case html::canvas_op_add_stop:
			add_stop(call);
			break;
		case html::canvas_op_create_pattern:
			create_pattern(call);
			break;
		case html::canvas_op_set_pattern_transform:
			set_pattern_transform(call);
			break;
		case html::canvas_op_release_gradient:
			m_gradients.erase(static_cast<html::uint_ptr>(n[0]));
			m_patterns.erase(static_cast<html::uint_ptr>(n[0]));
			break;

		case html::canvas_op_set_line_width:
			m_state.line_width = n[0];
			break;
		case html::canvas_op_set_line_cap:
			m_state.cap = static_cast<int>(n[0]);
			break;
		case html::canvas_op_set_line_join:
			m_state.join = static_cast<int>(n[0]);
			break;
		case html::canvas_op_set_miter_limit:
			m_state.miter = n[0];
			break;
		case html::canvas_op_set_line_dash:
			set_line_dash(call);
			break;
		case html::canvas_op_set_line_dash_offset:
			m_state.dash_offset = n[0];
			break;

		case html::canvas_op_fill:
		case html::canvas_op_stroke:
			paint_path(call);
			break;
		case html::canvas_op_fill_rect:
		case html::canvas_op_stroke_rect:
		case html::canvas_op_clear_rect:
			paint_rect(call);
			break;

		case html::canvas_op_set_font:
			set_font(call);
			break;
		case html::canvas_op_set_text_align:
			m_state.text.align = static_cast<int>(n[0]);
			break;
		case html::canvas_op_set_text_baseline:
			m_state.text.baseline = static_cast<int>(n[0]);
			break;
		case html::canvas_op_set_text_style:
			set_text_style(call);
			break;
		case html::canvas_op_fill_text:
		case html::canvas_op_stroke_text:
			draw_text(call);
			break;

		case html::canvas_op_draw_image:
		case html::canvas_op_draw_canvas:
		case html::canvas_op_draw_media:
			draw_image(call);
			break;
		case html::canvas_op_clear:
			clear();
			break;
		}
	}

	void canvas::save()
	{
		m_state.clips = m_clips.size();
		m_saved.push_back(m_state);
	}

	void canvas::restore()
	{
		if(m_saved.empty()) return;

		m_state = m_saved.back();
		m_saved.pop_back();
		if(m_open) pop_clips(std::min(m_pushed_clips, m_state.clips));
		m_clips.resize(std::min(m_clips.size(), m_state.clips));
	}

	void canvas::reset()
	{
		if(m_open) pop_clips(0);

		m_state = state();
		m_saved.clear();
		m_clips.clear();
		m_path = canvas_path();
		m_other_path = canvas_path();
	}

	// the path an op is about: this one or the Path2D
	const canvas_path& canvas::path_for(const html::canvas_call& call) const
	{
		return call.count > 1 && call.num[1] == 1 ? m_other_path : m_path;
	}

	void canvas::clip(const html::canvas_call& call)
	{
		const bool even_odd = call.count > 0 && call.num[0] == 1;
		const auto geometry = path_for(call).geometry(even_odd ? draw::fill_rule::even_odd : draw::fill_rule::nonzero);

		m_clips.push_back(geometry ? *geometry : draw::path::from_rect({0, 0, 0, 0}));
		if(m_open) push_clips();
	}

	void canvas::set_opaque(bool opaque)
	{
		if(opaque == m_opaque) return;

		m_opaque = opaque;
		if(!begin()) return;

		m_dc->set_text_antialias(opaque ? draw::text_antialias::cleartype : draw::text_antialias::grayscale);
		pop_clips(0);
		m_dc->set_transform({});
		m_dc->clear(clear_color());
		push_clips();
	}

	bool canvas::parse_color(container& owner, const std::string& text, html::web_color& out)
	{
		const auto tokens = html::normalize(text, html::f_componentize | html::f_remove_whitespace);
		if(tokens.size() != 1 || !html::parse_color(tokens[0], out, &owner)) return false;

		if(out.is_current_color) out = html::web_color(0, 0, 0, 255);
		return true;
	}

	void canvas::set_line_dash(const html::canvas_call& call)
	{
		// long lists come in call.data
		const double* values = call.data.empty() ? call.num : call.data.data();
		const size_t given = call.data.empty() ? static_cast<size_t>(call.count) : call.data.size();
		std::vector<float> dashes;
		for(size_t i = 0; i < given; i++)
		{
			dashes.push_back(static_cast<float>(values[i]));
		}

		// an odd count repeats, all zeros is solid
		const bool any = std::any_of(dashes.begin(), dashes.end(), [](float d) { return d > 0; });
		if(!any) dashes.clear();

		const size_t count = dashes.size();
		if(count % 2 == 1)
		{
			dashes.resize(count * 2);
			std::copy_n(dashes.begin(), count, dashes.begin() + count);
		}
		m_state.dash = std::move(dashes);
	}

	void canvas::set_shadow(const html::canvas_call& call)
	{
		if(call.count >= 3)
		{
			m_state.shadow_blur = std::max(0.0, finite(call.num[0]));
			m_state.shadow_x = finite(call.num[1]);
			m_state.shadow_y = finite(call.num[2]);
		}

		html::web_color color;
		if(!call.text.empty() && parse_color(m_owner, call.text, color)) m_state.shadow_color = color;
	}

	void canvas::set_filter(const std::string& text)
	{
		html::css_filter filter;
		const auto tokens = html::normalize(text, html::f_componentize);
		if(text.empty() || !html::parse_filter(tokens, filter, &m_owner)) filter.clear();

		const double font_size = m_state.font.size;
		for(auto& fn : filter)
		{
			fn.blur = html::css_length(static_cast<float>(filter_px(fn.blur, font_size)), html::css_units_px);
			fn.x = html::css_length(static_cast<float>(filter_px(fn.x, font_size)), html::css_units_px);
			fn.y = html::css_length(static_cast<float>(filter_px(fn.y, font_size)), html::css_units_px);
			if(fn.color.is_current_color) fn.color = html::web_color(0, 0, 0, 255);
		}
		m_state.filter = filter;
	}

	void canvas::draw(const draw_function& op)
	{
		if(!begin()) return;

		const int mode = m_state.composite;
		const bool direct =
			mode == html::canvas_composite_source_over || mode == html::canvas_composite_lighter || mode == html::canvas_composite_copy;
		if(!direct || has_shadow() || !m_state.filter.empty())
		{
			draw_layer(op);
			return;
		}

		if(mode == html::canvas_composite_lighter)
			m_dc->set_primitive_blend(draw::primitive_blend::add);
		else if(mode == html::canvas_composite_copy)
			m_dc->set_primitive_blend(draw::primitive_blend::copy);
		else
			m_dc->set_primitive_blend(draw::primitive_blend::source_over);

		m_dc->set_transform(m_state.transform);
		op(*m_dc);
		m_dc->set_primitive_blend(draw::primitive_blend::source_over);
	}

	bool canvas::has_shadow() const
	{
		const state& s = m_state;
		return s.shadow_color.alpha > 0 && (s.shadow_blur > 0 || s.shadow_x != 0 || s.shadow_y != 0);
	}

	// drawn into a layer (the specification's image A) and filtered; its shadow (B) is composited, then A
	void canvas::draw_layer(const draw_function& op)
	{
		if(!m_scratch)
		{
			draw::bitmap_options options;
			options.target = true;
			m_scratch = m_dc->create_bitmap(m_width, m_height, options);
			if(!m_scratch) return;
		}

		// clips belong to the target
		pop_clips(0);
		m_dc->set_target(m_scratch.get());
		m_dc->set_transform({});
		m_dc->clear({0, 0, 0, 0});
		m_dc->set_transform(m_state.transform);
		op(*m_dc);
		m_dc->set_target(m_bitmap.get());
		push_clips();

		std::shared_ptr<draw::image> image = m_scratch;
		if(!m_state.filter.empty())
		{
			if(auto filtered = filter_image(*m_dc, image, m_state.filter, 1.0)) image = filtered;
		}

		if(has_shadow()) composite_shadow(*image);
		composite(*image);
		m_dc->set_transform(m_state.transform);
	}

	void canvas::composite_shadow(draw::image& image)
	{
		draw::effect_ptr blur = m_dc->create_effect(draw::effect::kind::shadow);
		draw::effect_ptr move = m_dc->create_effect(draw::effect::kind::affine);
		if(!blur || !move) return;

		// the deviation is half the blur; the offsets ignore the transform
		blur->set_input(0, &image);
		blur->set_blur(static_cast<float>(std::clamp(m_state.shadow_blur / 2, 0.0, 250.0)));
		blur->set_shadow_color(render::color(m_state.shadow_color));
		blur->set_shadow_quality(true);
		move->set_input(0, blur.get());
		move->set_affine(draw::matrix::translation(static_cast<float>(m_state.shadow_x), static_cast<float>(m_state.shadow_y)),
		                 draw::interpolation::linear);
		composite(*move);
	}

	void canvas::composite(draw::image& image)
	{
		// by html::canvas_composite
		static const draw::composite modes[] = {
			draw::composite::source_over,
			draw::composite::source_copy,
			draw::composite::source_in,
			draw::composite::source_out,
			draw::composite::source_atop,
			draw::composite::destination_over,
			draw::composite::destination_in,
			draw::composite::destination_out,
			draw::composite::destination_atop,
			draw::composite::xor_,
			draw::composite::plus,
		};

		const int mode = m_state.composite;
		m_dc->set_transform({});
		if(mode >= 0 && mode < static_cast<int>(std::size(modes)))
			m_dc->draw_image(image, nullptr, nullptr, draw::interpolation::nearest, modes[mode]);
		else
			blend(image, mode);
		m_dc->set_transform(m_state.transform);
	}

	void canvas::blend(draw::image& image, int mode)
	{
		// from html::canvas_composite_multiply on
		static const draw::blend_mode modes[] = {
			draw::blend_mode::multiply,   draw::blend_mode::screen,      draw::blend_mode::overlay,    draw::blend_mode::darken,
			draw::blend_mode::lighten,    draw::blend_mode::color_dodge, draw::blend_mode::color_burn, draw::blend_mode::hard_light,
			draw::blend_mode::soft_light, draw::blend_mode::difference,  draw::blend_mode::exclusion,  draw::blend_mode::hue,
			draw::blend_mode::saturation, draw::blend_mode::color,       draw::blend_mode::luminosity,
		};

		draw::bitmap_ptr backdrop = m_dc->create_bitmap(m_width, m_height, {});
		draw::effect_ptr effect = m_dc->create_effect(draw::effect::kind::blend);
		if(!backdrop || !effect) return;

		backdrop->copy_from(nullptr, *m_bitmap, nullptr);
		effect->set_input(0, backdrop.get());
		effect->set_input(1, &image);
		effect->set_blend(modes[std::clamp(mode - static_cast<int>(html::canvas_composite_multiply), 0, 14)]);
		m_dc->draw_image(*effect, nullptr, nullptr, draw::interpolation::nearest, draw::composite::source_copy);
	}

	bool canvas::query(html::canvas_query_code query, const html::canvas_call& call, std::vector<double>& out)
	{
		if(query == html::canvas_query_measure_text) return measure_text(call, out);
		if(query != html::canvas_query_point_in_path && query != html::canvas_query_point_in_stroke) return false;
		if(call.count < 2) return false;

		const double* n = call.num;
		out = {0};
		if(!std::isfinite(n[0]) || !std::isfinite(n[1])) return true;

		const canvas_path& path = call.count > 3 && n[3] == 1 ? m_other_path : m_path;
		const draw::point point = {static_cast<float>(n[0]), static_cast<float>(n[1])};
		bool hit = false;
		if(query == html::canvas_query_point_in_path)
		{
			const bool even_odd = call.count > 2 && n[2] == 1;
			const auto geometry = path.geometry(even_odd ? draw::fill_rule::even_odd : draw::fill_rule::nonzero);
			hit = geometry && geometry->fill_contains(point);
		}
		else if(const auto geometry = user_geometry(path, draw::fill_rule::nonzero))
		{
			const draw::stroke style = stroke_style();
			hit = geometry->stroke_contains(point, static_cast<float>(m_state.line_width), &style, m_state.transform);
		}
		out = {hit ? 1.0 : 0.0};
		return true;
	}
} // namespace yurba::html::render
