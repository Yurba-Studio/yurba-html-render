#pragma once
#include <yurba/html/document_container.h>
#include <yurba/html/render/base.h>
#include <optional>
#include <vector>

namespace yurba::html::render
{
	// the six numbers of a canvas transform
	draw::matrix numbers_matrix(const double* n);
	// false if there is none
	bool invert(const draw::matrix& m, draw::matrix& out);

	// A canvas path. As the specification says, points are transformed when they are added, so it is in bitmap px.
	class canvas_path
	{
		public:
			void move_to(double x, double y, const draw::matrix& m);
			void line_to(double x, double y, const draw::matrix& m);
			void bezier_to(double x1, double y1, double x2, double y2, double x, double y, const draw::matrix& m);
			void quadratic_to(double x1, double y1, double x, double y, const draw::matrix& m);
			void ellipse(double x, double y, double rx, double ry, double rotation, double start, double end, bool ccw,
			             const draw::matrix& m);
			void rect(double x, double y, double w, double h, const draw::matrix& m);
			void close();

			// op is a command that adds to a path, n its operands
			void add(int op, const double* n, const draw::matrix& m);
			// commands with their operands, as canvas_op_path_data has them
			void add_data(const std::vector<double>& data, const draw::matrix& m);

			// none without a figure that draws something
			std::optional<draw::path> geometry(draw::fill_rule rule) const;
			// the path if it is one upright rectangle
			std::optional<draw::rect> rectangle() const;

		private:
			std::vector<draw::path::figure> m_figures;
			draw::point m_point;
			bool m_has_point = false;

			void start_figure(draw::point p);
			draw::path::figure& current_figure();
			void add_line(draw::point p);
			void add_bezier(draw::point c1, draw::point c2, draw::point p);
	};
} // namespace yurba::html::render
