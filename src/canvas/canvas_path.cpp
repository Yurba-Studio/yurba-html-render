#include "canvas_path.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace yurba::html::render
{
	namespace
	{
		constexpr double k_turn = 2 * std::numbers::pi;

		draw::point apply(const draw::matrix& m, double x, double y)
		{
			return {static_cast<float>(x * m.m11 + y * m.m21 + m.dx), static_cast<float>(x * m.m12 + y * m.m22 + m.dy)};
		}

		// more than a full turn is the whole ellipse; otherwise it wraps in the given direction
		double sweep_of(double start, double end, bool ccw)
		{
			if(!ccw && end - start >= k_turn) return k_turn;
			if(ccw && start - end >= k_turn) return -k_turn;
			if(!ccw && start > end) return k_turn - std::fmod(start - end, k_turn);
			if(ccw && start < end) return -(k_turn - std::fmod(end - start, k_turn));
			return end - start;
		}

		// -1: not a path command
		int operand_count(int op)
		{
			switch(op)
			{
			case html::canvas_op_move_to:
			case html::canvas_op_line_to:
				return 2;
			case html::canvas_op_bezier_to:
			case html::canvas_op_arc:
			case html::canvas_op_set_transform:
				return 6;
			case html::canvas_op_quadratic_to:
			case html::canvas_op_rect:
				return 4;
			case html::canvas_op_ellipse:
				return 8;
			case html::canvas_op_close_path:
				return 0;
			default:
				return -1;
			}
		}
	} // namespace

	draw::matrix numbers_matrix(const double* n)
	{
		auto f = [](double v)
		{
			return static_cast<float>(v);
		};
		return {f(n[0]), f(n[1]), f(n[2]), f(n[3]), f(n[4]), f(n[5])};
	}

	bool invert(const draw::matrix& m, draw::matrix& out)
	{
		const double det = static_cast<double>(m.m11) * m.m22 - static_cast<double>(m.m12) * m.m21;
		if(!(std::abs(det) > 1e-12) || !std::isfinite(det)) return false;

		out.m11 = static_cast<float>(m.m22 / det);
		out.m12 = static_cast<float>(-m.m12 / det);
		out.m21 = static_cast<float>(-m.m21 / det);
		out.m22 = static_cast<float>(m.m11 / det);
		out.dx = static_cast<float>((static_cast<double>(m.m21) * m.dy - static_cast<double>(m.m22) * m.dx) / det);
		out.dy = static_cast<float>((static_cast<double>(m.m12) * m.dx - static_cast<double>(m.m11) * m.dy) / det);
		return true;
	}

	void canvas_path::start_figure(draw::point p)
	{
		draw::path::figure f;
		f.start = p;

		// an empty figure before it is dropped
		if(!m_figures.empty() && m_figures.back().segments.empty() && !m_figures.back().closed)
			m_figures.back() = f;
		else
			m_figures.push_back(f);

		m_point = p;
		m_has_point = true;
	}

	draw::path::figure& canvas_path::current_figure()
	{
		if(m_figures.empty() || m_figures.back().closed)
		{
			draw::path::figure f;
			f.start = m_point;
			m_figures.push_back(f);
		}
		return m_figures.back();
	}

	void canvas_path::add_line(draw::point p)
	{
		draw::path::segment s;
		s.kind = draw::path::segment::line;
		s.p[0] = p;
		current_figure().segments.push_back(s);
		m_point = p;
	}

	void canvas_path::add_bezier(draw::point c1, draw::point c2, draw::point p)
	{
		draw::path::segment s;
		s.kind = draw::path::segment::cubic;
		s.p[0] = c1;
		s.p[1] = c2;
		s.p[2] = p;
		current_figure().segments.push_back(s);
		m_point = p;
	}

	void canvas_path::move_to(double x, double y, const draw::matrix& m)
	{
		start_figure(apply(m, x, y));
	}

	void canvas_path::line_to(double x, double y, const draw::matrix& m)
	{
		if(!m_has_point)
			move_to(x, y, m);
		else
			add_line(apply(m, x, y));
	}

	void canvas_path::bezier_to(double x1, double y1, double x2, double y2, double x, double y, const draw::matrix& m)
	{
		if(!m_has_point) move_to(x1, y1, m);
		add_bezier(apply(m, x1, y1), apply(m, x2, y2), apply(m, x, y));
	}

	void canvas_path::quadratic_to(double x1, double y1, double x, double y, const draw::matrix& m)
	{
		if(!m_has_point) move_to(x1, y1, m);

		const draw::point start = m_point;
		const draw::point c = apply(m, x1, y1);
		const draw::point end = apply(m, x, y);
		add_bezier({start.x + 2.0f / 3.0f * (c.x - start.x), start.y + 2.0f / 3.0f * (c.y - start.y)},
		           {end.x + 2.0f / 3.0f * (c.x - end.x), end.y + 2.0f / 3.0f * (c.y - end.y)}, end);
	}

	void canvas_path::ellipse(double x, double y, double rx, double ry, double rotation, double start, double end, bool ccw,
	                          const draw::matrix& m)
	{
		const double sweep = sweep_of(start, end, ccw);
		const draw::matrix e = draw::matrix::scale(static_cast<float>(rx), static_cast<float>(ry)) *
		                       draw::matrix::rotation(static_cast<float>(rotation * 360 / k_turn)) *
		                       draw::matrix::translation(static_cast<float>(x), static_cast<float>(y)) * m;

		const draw::point first = apply(e, std::cos(start), std::sin(start));
		if(m_has_point)
			add_line(first);
		else
			start_figure(first);

		if(sweep == 0) return;

		if(rx == 0 || ry == 0)
		{
			add_line(apply(e, std::cos(start + sweep), std::sin(start + sweep)));
			return;
		}

		const int pieces = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / (k_turn / 4) - 1e-9)));
		const double step = sweep / pieces;
		const double k = 4.0 / 3.0 * std::tan(step / 4);
		double a = start;
		for(int i = 0; i < pieces; i++)
		{
			const double b = i == pieces - 1 ? start + sweep : a + step;
			const double ca = std::cos(a);
			const double sa = std::sin(a);
			const double cb = std::cos(b);
			const double sb = std::sin(b);
			add_bezier(apply(e, ca - k * sa, sa + k * ca), apply(e, cb + k * sb, sb - k * cb), apply(e, cb, sb));
			a = b;
		}
	}

	void canvas_path::rect(double x, double y, double w, double h, const draw::matrix& m)
	{
		move_to(x, y, m);
		add_line(apply(m, x + w, y));
		add_line(apply(m, x + w, y + h));
		add_line(apply(m, x, y + h));
		close();
	}

	void canvas_path::close()
	{
		if(m_figures.empty() || !m_has_point) return;

		draw::path::figure& f = m_figures.back();
		f.closed = true;
		m_point = f.start;
	}

	void canvas_path::add(int op, const double* n, const draw::matrix& m)
	{
		switch(op)
		{
		case html::canvas_op_move_to:
			move_to(n[0], n[1], m);
			break;
		case html::canvas_op_line_to:
			line_to(n[0], n[1], m);
			break;
		case html::canvas_op_bezier_to:
			bezier_to(n[0], n[1], n[2], n[3], n[4], n[5], m);
			break;
		case html::canvas_op_quadratic_to:
			quadratic_to(n[0], n[1], n[2], n[3], m);
			break;
		case html::canvas_op_arc:
			ellipse(n[0], n[1], n[2], n[2], 0, n[3], n[4], n[5] != 0, m);
			break;
		case html::canvas_op_ellipse:
			ellipse(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7] != 0, m);
			break;
		case html::canvas_op_rect:
			rect(n[0], n[1], n[2], n[3], m);
			break;
		case html::canvas_op_close_path:
			close();
			break;
		default:
			break;
		}
	}

	void canvas_path::add_data(const std::vector<double>& data, const draw::matrix& m)
	{
		draw::matrix current = m;
		for(size_t i = 0; i < data.size();)
		{
			const int op = static_cast<int>(data[i++]);
			const int count = operand_count(op);
			if(count < 0 || i + count > data.size()) break;

			const double* n = data.data() + i;
			i += count;

			// addPath(path, matrix)
			if(op == html::canvas_op_set_transform)
				current = numbers_matrix(n) * m;
			else
				add(op, n, current);
		}
	}

	std::optional<draw::path> canvas_path::geometry(draw::fill_rule rule) const
	{
		const bool any = std::any_of(m_figures.begin(), m_figures.end(), [](const auto& f) { return !f.segments.empty(); });
		if(!any) return std::nullopt;

		draw::path ret;
		ret.set_fill_rule(rule);
		for(const auto& f : m_figures)
		{
			if(!f.segments.empty()) ret.add_figure(f);
		}
		return ret;
	}

	std::optional<draw::rect> canvas_path::rectangle() const
	{
		const draw::path::figure* only = nullptr;
		for(const auto& f : m_figures)
		{
			if(f.segments.empty()) continue;
			if(only) return std::nullopt;
			only = &f;
		}
		if(!only || only->segments.size() < 3 || only->segments.size() > 4) return std::nullopt;

		// four corners and maybe the first one again
		draw::point p[5] = {only->start, {}, {}, {}, only->start};
		for(size_t i = 0; i < only->segments.size(); i++)
		{
			if(only->segments[i].kind != draw::path::segment::line) return std::nullopt;
			p[i + 1] = only->segments[i].p[0];
		}

		auto same = [](float a, float b)
		{
			return std::abs(a - b) < 1e-3f;
		};
		if(!same(p[4].x, p[0].x) || !same(p[4].y, p[0].y)) return std::nullopt;

		const bool down_first = same(p[0].x, p[1].x) && same(p[1].y, p[2].y) && same(p[2].x, p[3].x) && same(p[3].y, p[0].y);
		const bool across_first = same(p[0].y, p[1].y) && same(p[1].x, p[2].x) && same(p[2].y, p[3].y) && same(p[3].x, p[0].x);
		if(!down_first && !across_first) return std::nullopt;

		return draw::rect{std::min(p[0].x, p[2].x), std::min(p[0].y, p[2].y), std::max(p[0].x, p[2].x), std::max(p[0].y, p[2].y)};
	}
} // namespace yurba::html::render
