#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <cstdint>
#include <yurba/html.h>
#include <yurba/display/draw.h>

namespace yurba::html::render
{
	using Microsoft::WRL::ComPtr;
	namespace draw = yurba::display::draw;

	// the device this thread draws on: the process's, or the one in memory while a software_drawing lives on the thread
	draw::device& drawing_device();

	class software_drawing
	{
		public:
			software_drawing();
			~software_drawing();
			software_drawing(const software_drawing&) = delete;
			software_drawing& operator=(const software_drawing&) = delete;

		private:
			bool m_before;
	};

	inline draw::color color(const html::web_color& c, float alpha = 1.0f)
	{
		return {c.red / 255.0f, c.green / 255.0f, c.blue / 255.0f, c.alpha / 255.0f * alpha};
	}

	inline draw::matrix matrix(const html::transform_matrix& m)
	{
		return {(float) m.a, (float) m.b, (float) m.c, (float) m.d, (float) m.e, (float) m.f};
	}

	inline draw::rect rect(const html::position& p)
	{
		return {(float) p.left(), (float) p.top(), (float) p.right(), (float) p.bottom()};
	}

	inline draw::rect rect(double x, double y, double w, double h)
	{
		return {(float) x, (float) y, (float) (x + w), (float) (y + h)};
	}

	inline draw::rect transform_rect(const draw::rect& r, const draw::matrix& m)
	{
		return m.bounds(r);
	}

	draw::path rounded_rect(const html::position& pos, const html::border_radiuses& radius);
	// the box with its radii as drawn: zero where a radius is, overlapping ones scaled down
	draw::rounded_box rounded_box(const html::position& pos, const html::border_radiuses& radius);
	bool has_radius(const html::border_radiuses& radius);
	// true if the visible part reaches no corner, so a plain rectangle will do
	bool corners_hidden(const html::position& box, const html::border_radiuses& radius, const draw::rect& visible);
	// premultiplied BGRA in; quality 0..1
	bool encode_image(const unsigned char* pixels, int width, int height, UINT pitch, bool jpeg, double quality, std::string& out);
} // namespace yurba::html::render
