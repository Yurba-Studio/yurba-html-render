#include "path_builder.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace yurba::html::render
{
	draw::path::figure& path_builder::current_figure()
	{
		if(m_figures.empty() || m_figures.back().closed || !m_has_point)
		{
			draw::path::figure f;
			f.start = m_point;
			m_figures.push_back(f);
			m_has_point = true;
		}
		return m_figures.back();
	}

	void path_builder::move_to(double x, double y)
	{
		m_point = {static_cast<float>(x), static_cast<float>(y)};
		m_has_point = true;

		draw::path::figure f;
		f.start = m_point;

		// an empty figure before it is dropped
		if(!m_figures.empty() && m_figures.back().segments.empty() && !m_figures.back().closed)
			m_figures.back() = f;
		else
			m_figures.push_back(f);
	}

	void path_builder::line_to(double x, double y)
	{
		if(!m_has_point)
		{
			move_to(x, y);
			return;
		}

		draw::path::segment s;
		s.kind = draw::path::segment::line;
		s.p[0] = {static_cast<float>(x), static_cast<float>(y)};
		current_figure().segments.push_back(s);
		m_point = s.p[0];
	}

	void path_builder::arc(double x, double y, double rx, double ry, double a1, double a2, bool negative)
	{
		constexpr double pi = std::numbers::pi;

		if(rx <= 0 || ry <= 0)
		{
			line_to(x, y);
			return;
		}

		while(!negative && a2 < a1)
		{
			a2 += 2 * pi;
		}
		while(negative && a2 > a1)
		{
			a2 -= 2 * pi;
		}

		auto at = [&](double a)
		{
			return draw::point{static_cast<float>(x + rx * std::cos(a)), static_cast<float>(y + ry * std::sin(a))};
		};

		// without a current point it starts the path
		const draw::point start = at(a1);
		line_to(start.x, start.y);

		const double span = a2 - a1;
		if(span == 0) return;

		// an arc segment can't be a whole ellipse
		const int pieces = std::max(1, static_cast<int>(std::ceil(std::abs(span) / (pi / 2) - 1e-9)));
		draw::path::figure& f = current_figure();
		for(int i = 1; i <= pieces; i++)
		{
			draw::path::segment s;
			s.kind = draw::path::segment::arc;
			s.p[0] = at(a1 + span * i / pieces);
			s.radii = {static_cast<float>(rx), static_cast<float>(ry)};
			s.clockwise = !negative;
			f.segments.push_back(s);
			m_point = s.p[0];
		}
	}

	void path_builder::close()
	{
		if(m_figures.empty() || !m_has_point) return;

		draw::path::figure& f = m_figures.back();
		f.closed = true;
		m_point = f.start;
	}

	draw::path path_builder::geometry() const
	{
		draw::path ret;
		ret.set_fill_rule(draw::fill_rule::nonzero);
		for(const auto& f : m_figures)
		{
			ret.add_figure(f);
		}
		return ret;
	}
} // namespace yurba::html::render
