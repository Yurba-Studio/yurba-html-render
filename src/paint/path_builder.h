#pragma once
#include <yurba/html/render/base.h>
#include <vector>

namespace yurba::html::render
{
	// arcs join the current point with a line, as in cairo
	class path_builder
	{
		public:
			void move_to(double x, double y);
			void line_to(double x, double y);
			// radians, y down; clockwise unless negative
			void arc(double x, double y, double rx, double ry, double a1, double a2, bool negative = false);
			void close();

			bool empty() const { return m_figures.empty(); }

			draw::path geometry() const;

		private:
			std::vector<draw::path::figure> m_figures;
			draw::point m_point;
			bool m_has_point = false;

			draw::path::figure& current_figure();
	};
} // namespace yurba::html::render
