#include "canvas.h"
#include "canvas_set.h"
#include <yurba/display/video.h>
#include <yurba/html/render/image.h>
#include <algorithm>
#include <cstring>

namespace yurba::html::render
{
	namespace
	{
		// in doubles, as the page gave it
		struct box
		{
				double x = 0;
				double y = 0;
				double w = 0;
				double h = 0;

				// negative sizes aren't mirrored
				void normalize()
				{
					if(w < 0)
					{
						x += w;
						w = -w;
					}
					if(h < 0)
					{
						y += h;
						h = -h;
					}
				}
		};

		// cuts from to the image and to alike; false if nothing is left
		bool cut_to_image(box& from, box& to, double width, double height)
		{
			from.normalize();
			to.normalize();
			if(from.w == 0 || from.h == 0 || to.w == 0 || to.h == 0) return false;

			const double x0 = std::max(from.x, 0.0);
			const double y0 = std::max(from.y, 0.0);
			const double x1 = std::min(from.x + from.w, width);
			const double y1 = std::min(from.y + from.h, height);
			if(x1 <= x0 || y1 <= y0) return false;

			const double kx = to.w / from.w;
			const double ky = to.h / from.h;
			to = {to.x + (x0 - from.x) * kx, to.y + (y0 - from.y) * ky, (x1 - x0) * kx, (y1 - y0) * ky};
			from = {x0, y0, x1 - x0, y1 - y0};
			return true;
		}

		// whole pixels of a canvas
		struct pixel_area
		{
				int left = 0;
				int top = 0;
				int right = 0;
				int bottom = 0;

				bool empty() const { return right <= left || bottom <= top; }
		};

		pixel_area area_inside(int x, int y, int width, int height, int canvas_width, int canvas_height)
		{
			return {std::max(0, x), std::max(0, y), static_cast<int>(std::min<int64_t>(canvas_width, static_cast<int64_t>(x) + width)),
			        static_cast<int>(std::min<int64_t>(canvas_height, static_cast<int64_t>(y) + height))};
		}
	} // namespace

	void canvas::draw_image(const html::canvas_call& call)
	{
		source_image source;
		if(!source_of(call, source)) return;

		// (dx, dy) | (dx, dy, dw, dh) | (sx, sy, sw, sh, dx, dy, dw, dh); canvas and media pass a handle first
		const int skip = call.op == html::canvas_op_draw_image ? 0 : 1;
		const double* a = call.num + skip;
		const int count = call.count - skip;

		box from = {0, 0, source.width, source.height};
		box to = {a[0], a[1], source.width, source.height};
		if(count == 4)
		{
			to = {a[0], a[1], a[2], a[3]};
		}
		else if(count >= 8)
		{
			from = {a[0], a[1], a[2], a[3]};
			to = {a[4], a[5], a[6], a[7]};
		}
		if(!cut_to_image(from, to, source.width, source.height)) return;

		auto f = [](double v)
		{
			return static_cast<float>(v);
		};

		// the bitmap can be smaller than the image
		const double kx = source.bitmap->width() / std::max(1.0, source.width);
		const double ky = source.bitmap->height() / std::max(1.0, source.height);
		const draw::rect src = {f(from.x * kx), f(from.y * ky), f((from.x + from.w) * kx), f((from.y + from.h) * ky)};
		const draw::rect dst = {f(to.x), f(to.y), f(to.x + to.w), f(to.y + to.h)};

		draw::interpolation mode = draw::interpolation::linear;
		if(!m_state.smoothing)
			mode = draw::interpolation::nearest;
		else if(m_state.quality == 2)
			mode = draw::interpolation::high_quality_cubic;
		else if(m_state.quality == 1)
			mode = draw::interpolation::multi_sample_linear;

		draw([&](draw::context& dc) { dc.draw_bitmap(*source.bitmap, dst, f(m_state.alpha), mode, &src); });
	}

	// false if there is nothing to draw; else the canvas's drawing is open
	bool canvas::source_of(const html::canvas_call& call, source_image& out)
	{
		if(call.op == html::canvas_op_draw_canvas) return canvas_source(static_cast<html::uint_ptr>(call.num[0]), out);
		if(call.op == html::canvas_op_draw_media) return call.count >= 3 && media_source(call.media, out);

		render::image_ptr image = m_owner.get_image(call.text);
		if(!image || !begin()) return false;

		out.bitmap = image->bitmap(*m_dc);
		out.width = image->width();
		out.height = image->height();
		return out.bitmap != nullptr;
	}

	bool canvas::canvas_source(html::uint_ptr id, source_image& out)
	{
		canvas* other = m_others.find(id);
		if(!other) return false;

		out.bitmap = other->finished_bitmap();
		out.width = other->m_width;
		out.height = other->m_height;
		if(!out.bitmap) return false;

		if(other == this)
		{
			// A canvas drawn onto itself (pdf.js halves a page this way for its thumbnail): a bitmap cannot be the target
			// and the source at once, so the source is a copy. Skipped, the thumbnail was the corner of the page at full size.
			out.bitmap = m_dc->create_bitmap(m_bitmap->width(), m_bitmap->height(), {});
			if(!out.bitmap || !out.bitmap->copy_from(nullptr, *m_bitmap, nullptr)) return false;
		}
		return begin();
	}

	bool canvas::media_source(html::media_player* media, source_image& out)
	{
		auto* video = dynamic_cast<yurba::display::video_source*>(media);
		if(!video || !begin()) return false;

		video->canvas_reads();
		video->take_frame();
		out.bitmap = draw::video_bitmap(*m_dc, *video);
		if(!out.bitmap) return false;

		out.width = out.bitmap->width();
		out.height = out.bitmap->height();

		// a suspended player keeps a smaller frame, but the source rectangle is in video pixels
		const html::media_status status = media->status();
		if(status.video_width > 0 && status.video_height > 0)
		{
			out.width = status.video_width;
			out.height = status.video_height;
		}
		return true;
	}

	void canvas::clear()
	{
		reset();
		clear_pixels();
	}

	void canvas::clear_pixels()
	{
		if(!begin()) return;

		pop_clips(0); // the next begin() puts them back
		m_dc->set_transform({});
		m_dc->clear(clear_color());
	}

	draw::bitmap_ptr canvas::finished_bitmap()
	{
		end();
		return ready() ? m_bitmap : nullptr;
	}

	draw::bitmap_ptr canvas::snapshot()
	{
		const draw::bitmap_ptr bitmap = finished_bitmap();
		if(!bitmap) return nullptr;
		if(m_snapshot && !m_changed) return m_snapshot;

		// a new bitmap each time: tiles still drawing the old one keep it
		draw::bitmap_ptr copy = m_dc->create_bitmap(m_width, m_height, {});
		if(!copy || !copy->copy_from(nullptr, *bitmap, nullptr)) return nullptr;

		m_snapshot = copy;
		m_changed = false;
		return copy;
	}

	bool canvas::read(int x, int y, int width, int height, std::vector<unsigned char>& pixels)
	{
		if(!finished_bitmap()) return false;

		pixels.assign(static_cast<size_t>(width) * height * 4, 0);
		const pixel_area a = area_inside(x, y, width, height, m_width, m_height);
		if(a.empty()) return true;

		draw::bitmap_options options;
		options.cpu_read = true;
		draw::bitmap_ptr copy = m_dc->create_bitmap(a.right - a.left, a.bottom - a.top, options);
		if(!copy) return false;

		const draw::point origin = {0, 0};
		const draw::rect from = {(float) a.left, (float) a.top, (float) a.right, (float) a.bottom};
		if(!copy->copy_from(&origin, *m_bitmap, &from)) return false;

		uint32_t pitch = 0;
		const uint8_t* bits = copy->map(pitch);
		if(!bits) return false;

		for(int row = a.top; row < a.bottom; row++)
		{
			unsigned char* to = &pixels[(static_cast<size_t>(row - y) * width + (a.left - x)) * 4];
			memcpy(to, bits + static_cast<size_t>(row - a.top) * pitch, static_cast<size_t>(a.right - a.left) * 4);
		}
		copy->unmap();
		return true;
	}

	bool canvas::write(int x, int y, int width, int height, const unsigned char* pixels)
	{
		if(!finished_bitmap()) return false;

		m_changed = true;
		const pixel_area a = area_inside(x, y, width, height, m_width, m_height);
		if(a.empty()) return true;

		const unsigned char* from = pixels + (static_cast<size_t>(a.top - y) * width + (a.left - x)) * 4;
		return m_bitmap->write(a.left, a.top, a.right - a.left, a.bottom - a.top, from, width * 4);
	}
} // namespace yurba::html::render
