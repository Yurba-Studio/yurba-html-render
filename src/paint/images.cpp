#include "images.h"
#include <yurba/html/render/image_decoder.h>
#include <algorithm>
#include <cmath>
#include <mutex>

namespace yurba::html::render
{
	using html::operator""_px;

	namespace
	{
		// the most pixels a vector image is drawn with
		constexpr int64_t k_max_vector_pixels = 16ll * 1024 * 1024;
		// smaller images (icons) are cheap as shapes every time
		constexpr int64_t k_min_texture_pixels = 200 * 200;
		constexpr uint64_t k_texture_budget = 64ull * 1024 * 1024;
		constexpr size_t k_max_textures = 24;
		constexpr size_t k_max_slices = 64;

		bool fits(int width, int height)
		{
			const UINT max = draw::device::get().max_bitmap_size();
			return width > 0 && height > 0 && (UINT) width <= max && (UINT) height <= max &&
			       (int64_t) width * height <= k_max_vector_pixels;
		}

		// absorbs float noise: 60.00001 must be 60, not 61
		int whole_pixels(double size)
		{
			return static_cast<int>(std::ceil(size - 0.01));
		}

		bool is_pixelated(int image_rendering)
		{
			return image_rendering == html::image_rendering_pixelated || image_rendering == html::image_rendering_crisp_edges;
		}

		// repeated in the directions it repeats in; clamped it would smear its edges, so the other ones are cut to the image
		void fill_repeated(draw_context& ctx, const html::background_layer& layer, const draw::bitmap_ptr& bitmap, draw::interpolation mode)
		{
			const bool repeat_x = layer.repeat == html::background_repeat_repeat || layer.repeat == html::background_repeat_repeat_x;
			const bool repeat_y = layer.repeat == html::background_repeat_repeat || layer.repeat == html::background_repeat_repeat_y;
			const draw::rect origin = render::rect(layer.origin_box);
			const draw::rect clip = render::rect(layer.clip_box);

			draw::paint brush;
			brush.kind = draw::paint::pattern;
			brush.pattern_bitmap = bitmap;
			brush.extend_x = repeat_x ? draw::extend::wrap : draw::extend::clamp;
			brush.extend_y = repeat_y ? draw::extend::wrap : draw::extend::clamp;
			brush.filter = mode == draw::interpolation::high_quality_cubic ? draw::interpolation::linear : mode;
			brush.transform =
				draw::matrix::scale((float) layer.origin_box.width / bitmap->width(), (float) layer.origin_box.height / bitmap->height()) *
				draw::matrix::translation((float) layer.origin_box.x, (float) layer.origin_box.y);

			draw::rect area = clip;
			if(!repeat_x)
			{
				area.left = origin.left;
				area.right = origin.right;
			}
			if(!repeat_y)
			{
				area.top = origin.top;
				area.bottom = origin.bottom;
			}

			area = intersect(area, clip);
			if(!empty(area)) ctx.dc().fill_rect(area, brush);
		}
	} // namespace

	image_ptr image_of(const std::shared_ptr<html::svg_picture>& picture)
	{
		{
			std::lock_guard<std::mutex> guard(*picture->lock);
			if(picture->drawing) return std::static_pointer_cast<image>(picture->drawing);
		}

		image_ptr made = svg_picture_image(picture);
		if(!made) return nullptr;

		// another thread may have been faster
		std::lock_guard<std::mutex> guard(*picture->lock);
		if(!picture->drawing) picture->drawing = made;
		return std::static_pointer_cast<image>(picture->drawing);
	}

	void image_painter::draw(draw_context& ctx, const html::background_layer& layer, image_ptr img)
	{
		if(!img || (layer.clip_box.width == 0_px && layer.clip_box.height == 0_px)) return;

		const float w = (float) layer.origin_box.width;
		const float h = (float) layer.origin_box.height;
		if(w <= 0 || h <= 0) return;

		draw::context& dc = ctx.dc();
		const double device_w = std::hypot(ctx.world.m11, ctx.world.m12) * w;
		const double device_h = std::hypot(ctx.world.m21, ctx.world.m22) * h;

		if(img->vector)
		{
			const int width = whole_pixels(device_w);
			const int height = whole_pixels(device_h);

			// one that draws itself as shapes: no bitmap of this size is made on the CPU
			if(layer.repeat == html::background_repeat_no_repeat && img->vector->can_draw())
			{
				draw_vector(ctx, layer, img->vector, width, height);
				return;
			}

			if(fits(width, height))
			{
				if(image_ptr rendered = img->vector->render(width, height)) img = rendered;
			}
		}

		draw::bitmap_ptr bitmap = img->bitmap(dc);
		if(!bitmap) return;

		draw::interpolation mode = draw::interpolation::linear;
		if(is_pixelated(layer.image_rendering))
			mode = draw::interpolation::nearest;
		else if(device_w < bitmap->width() * 0.75 || device_h < bitmap->height() * 0.75)
			mode = draw::interpolation::high_quality_cubic;

		m_clips.sync(ctx);

		const bool as_layer = push_layer_clip(ctx, layer);
		dc.set_transform(ctx.target_matrix(ctx.world));
		if(layer.repeat == html::background_repeat_no_repeat)
			dc.draw_bitmap(*bitmap, render::rect(layer.origin_box), 1.0f, mode);
		else
			fill_repeated(ctx, layer, bitmap, mode);
		pop_rect_clip(ctx, as_layer);
		ctx.apply_world();
	}

	void image_painter::draw_vector(draw_context& ctx, const html::background_layer& layer, const std::shared_ptr<vector_source>& source,
	                                int width, int height)
	{
		draw::bitmap* texture = texture_of(ctx, source, width, height);

		m_clips.sync(ctx);

		const bool as_layer = push_layer_clip(ctx, layer);
		const draw::matrix m = ctx.target_matrix(ctx.world);
		if(texture)
		{
			ctx.dc().set_transform(m);
			ctx.dc().draw_bitmap(*texture, render::rect(layer.origin_box));
		}
		else
		{
			source->draw(ctx.dc(), render::rect(layer.origin_box), m);
		}
		pop_rect_clip(ctx, as_layer);
		ctx.apply_world();
	}

	draw::bitmap* image_painter::texture_of(draw_context& ctx, const std::shared_ptr<vector_source>& source, int width, int height)
	{
		if(!fits(width, height) || (int64_t) width * height < k_min_texture_pixels) return nullptr;

		const ULONGLONG now = GetTickCount64();
		auto it = std::find_if(m_textures.begin(), m_textures.end(), [&](const vector_texture& t)
		                       { return t.source == source && t.width == (UINT) width && t.height == (UINT) height; });

		if(it == m_textures.end())
		{
			// the first draw is of the shapes
			vector_texture t;
			t.source = source;
			t.width = (UINT) width;
			t.height = (UINT) height;
			t.used = now;
			m_textures.push_front(std::move(t));
			if(m_textures.size() > k_max_textures) m_textures.pop_back();
			return nullptr;
		}

		m_textures.splice(m_textures.begin(), m_textures, it);
		const bool again = now - it->used <= 1000;
		it->used = now;
		if(it->bitmap && it->generation == ctx.generation()) return it->bitmap.get();

		it->bitmap.reset();
		if(!again) return nullptr;

		it->bitmap = make_texture(ctx, *source, it->width, it->height);
		if(!it->bitmap) return nullptr;
		it->generation = ctx.generation();

		uint64_t bytes = 0;
		for(auto t = m_textures.begin(); t != m_textures.end(); ++t)
		{
			if(t->bitmap) bytes += static_cast<uint64_t>(t->width) * t->height * 4;
			if(bytes > k_texture_budget && t != m_textures.begin()) t->bitmap.reset();
		}
		return it->bitmap.get();
	}

	draw::bitmap_ptr image_painter::make_texture(draw_context& ctx, vector_source& source, UINT width, UINT height)
	{
		draw::context& dc = ctx.dc();

		draw::bitmap_options options;
		options.target = true;
		draw::bitmap_ptr bitmap = dc.create_bitmap(width, height, options);
		if(!bitmap) return nullptr;

		ctx.pop_clips(0);
		dc.set_target(bitmap.get());
		dc.set_transform({});
		dc.clear({0, 0, 0, 0});
		source.draw(dc, {0, 0, static_cast<float>(width), static_cast<float>(height)}, {});
		dc.set_transform({});
		dc.set_target(ctx.current().bitmap.get());
		return bitmap;
	}

	void image_painter::draw_slice(draw_context& ctx, image_ptr img, const html::position& src, const html::position& dst,
	                               const html::position& clip, int image_rendering)
	{
		if(!img || img->width() <= 0 || img->height() <= 0) return;

		draw::context& dc = ctx.dc();
		const double scale = std::max(std::hypot(ctx.world.m11, ctx.world.m12), std::hypot(ctx.world.m21, ctx.world.m22));
		const float image_w = (float) img->width();
		const float image_h = (float) img->height();

		if(img->vector)
		{
			// all parts of a border share one scale, so one rendering
			const double k = scale * std::max((float) dst.width / (float) src.width, (float) dst.height / (float) src.height);
			const int w = std::max(1, (int) std::lround(image_w * k));
			const int h = std::max(1, (int) std::lround(image_h * k));
			if(fits(w, h))
			{
				if(image_ptr rendered = img->vector->render(w, h)) img = rendered;
			}
		}

		draw::bitmap_ptr bitmap = img->bitmap(dc);
		if(!bitmap) return;

		// in the bitmap's pixels
		const float kx = bitmap->width() / image_w;
		const float ky = bitmap->height() / image_h;
		const draw::rect from = {(float) src.x * kx, (float) src.y * ky, (float) (src.x + src.width) * kx,
		                         (float) (src.y + src.height) * ky};
		const draw::rect to = render::rect(dst);

		draw::interpolation mode = draw::interpolation::linear;
		if(is_pixelated(image_rendering))
			mode = draw::interpolation::nearest;
		else if(scale * to.width() < from.width() * 0.75 || scale * to.height() < from.height() * 0.75)
			mode = draw::interpolation::high_quality_cubic;

		m_clips.sync(ctx);

		const draw::rect cut = intersect(render::rect(clip), to);
		if(empty(cut)) return;

		const bool whole = cut.left <= to.left && cut.top <= to.top && cut.right >= to.right && cut.bottom >= to.bottom;
		const bool as_layer = !whole && push_rect_clip(ctx, cut);
		dc.set_transform(ctx.target_matrix(ctx.world));

		if(draw::bitmap_ptr part = slice_of(dc, bitmap, from))
			dc.draw_bitmap(*part, to, 1.0f, mode);
		else
			dc.draw_bitmap(*bitmap, to, 1.0f, mode, &from);
		if(!whole) pop_rect_clip(ctx, as_layer);
		ctx.apply_world();
	}

	// a bitmap of its own: a source rectangle would filter in neighboring pixels at the edges
	draw::bitmap_ptr image_painter::slice_of(draw::context& dc, const draw::bitmap_ptr& source, const draw::rect& rect)
	{
		auto whole = [](float v, uint32_t max)
		{
			return (float) std::clamp(std::lround(v), 0l, (long) max);
		};

		const draw::rect r = {whole(rect.left, source->width()), whole(rect.top, source->height()), whole(rect.right, source->width()),
		                      whole(rect.bottom, source->height())};
		if(empty(r)) return nullptr;

		auto it = std::find_if(m_slices.begin(), m_slices.end(),
		                       [&](const slice& s)
		                       {
								   return s.source == source && s.rect.left == r.left && s.rect.top == r.top && s.rect.right == r.right &&
			                              s.rect.bottom == r.bottom;
							   });
		if(it != m_slices.end())
		{
			m_slices.splice(m_slices.begin(), m_slices, it);
			return it->bitmap;
		}

		const draw::point origin = {0, 0};
		draw::bitmap_options options;
		options.mode = source->alpha_mode();
		draw::bitmap_ptr part = dc.create_bitmap((UINT) r.width(), (UINT) r.height(), options);
		if(!part || !part->copy_from(&origin, *source, &r)) return nullptr;

		m_slices.push_front({source, r, part});
		if(m_slices.size() > k_max_slices) m_slices.pop_back();
		return part;
	}

	void image_painter::trim_textures()
	{
		const ULONGLONG now = GetTickCount64();
		const uint64_t generation = draw::device::get().generation();

		m_textures.remove_if([&](const vector_texture& t) { return now - t.used > 2000 || (t.bitmap && t.generation != generation); });
	}

	void image_painter::clear_textures()
	{
		m_textures.clear();
	}

	uint64_t image_painter::slice_pixels() const
	{
		uint64_t ret = 0;
		for(const auto& s : m_slices)
		{
			ret += static_cast<uint64_t>(s.bitmap->width()) * s.bitmap->height();
		}
		return ret;
	}
} // namespace yurba::html::render
