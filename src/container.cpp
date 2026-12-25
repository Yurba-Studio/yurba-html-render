#include "container_parts.h"
#include "layers/filters.h"
#include "paint/background.h"
#include "paint/borders.h"
#include "paint/box_shadow.h"
#include "paint/text.h"
#include "system_settings.h"
#include <yurba/display/video.h>
#include <yurba/html/render/image_decoder.h>
#include <algorithm>
#include <cstdio>
#include <optional>

namespace yurba::html::render
{
	using html::operator""_px;

	namespace
	{
		// set while create_canvas_font runs create_font, which the host overrides
		thread_local bool t_canvas_font = false;

		font* font_of(html::uint_ptr handle)
		{
			return reinterpret_cast<font*>(handle);
		}

		// the part of box inside clip (null: all of it); none if they don't meet
		std::optional<html::position> clipped(const html::position& box, const html::position* clip)
		{
			if(!clip) return box;

			const html::pixel_t left = std::max(box.left(), clip->left());
			const html::pixel_t top = std::max(box.top(), clip->top());
			const html::pixel_t right = std::min(box.right(), clip->right());
			const html::pixel_t bottom = std::min(box.bottom(), clip->bottom());
			if(right <= left || bottom <= top) return std::nullopt;

			return html::position(left, top, right - left, bottom - top);
		}
	} // namespace

	container::container(std::shared_ptr<render::font_context> fonts) : m_fonts(std::move(fonts)), m_parts(std::make_unique<parts>(*this))
	{
		m_fonts->forget_failed_web_fonts();
	}

	container::~container()
	{
		// while the container is whole: they release their fonts through delete_font()
		m_parts->canvases.clear();
	}

	html::uint_ptr container::create_font(const html::font_description& descr, const html::document* doc, html::font_metrics* fm)
	{
		// Chrome makes the font at the zoomed size: its ascent, descent and line gap round in device px
		return m_parts->fonts.create(descr, doc, t_canvas_font ? 1.0 : device_pixel_ratio(), fm);
	}

	html::uint_ptr container::create_canvas_font(const html::font_description& descr, const html::document* doc, html::font_metrics* fm)
	{
		const bool before = t_canvas_font;
		t_canvas_font = true;
		const html::uint_ptr ret = create_font(descr, doc, fm);
		t_canvas_font = before;
		return ret;
	}

	void container::delete_font(html::uint_ptr handle)
	{
		m_parts->fonts.destroy(handle);
	}

	int container::web_font_state(const std::string& url)
	{
		return m_parts->fonts.web_font_state(url);
	}

	void container::web_font_data(const std::string& url, const std::string& data)
	{
		m_parts->fonts.web_font_data(url, data);
	}

	int container::font_installed(const std::string& family)
	{
		return m_parts->fonts.installed(family) ? 1 : 0;
	}

	html::pixel_t container::text_width(const char* text, html::uint_ptr handle)
	{
		font* f = font_of(handle);
		if(!f || !text) return 0;

		return html::pixel_t(static_cast<float>(f->text_width(text)));
	}

	bool container::text_used_extent(const char* text, html::uint_ptr handle, html::pixel_t& ascent, html::pixel_t& descent)
	{
		font* f = font_of(handle);
		double a = 0;
		double d = 0;
		if(!f || !text || !f->used_extent(text, a, d)) return false;

		ascent = html::pixel_t(static_cast<float>(a));
		descent = html::pixel_t(static_cast<float>(d));
		return true;
	}

	void container::draw_text(html::uint_ptr hdc, const char* text, html::uint_ptr handle, html::web_color color, const html::position& pos)
	{
		draw_context* ctx = painted_ctx_of(hdc);
		if(ctx && handle && text) paint_text(*ctx, m_parts->clips, text, handle, color, pos, lcd_text);
	}

	void container::draw_text_stroke(html::uint_ptr hdc, const char* text, html::uint_ptr handle, html::web_color color,
	                                 html::pixel_t width, const html::position& pos)
	{
		draw_context* ctx = painted_ctx_of(hdc);
		if(ctx && handle && text) paint_text_stroke(*ctx, m_parts->clips, text, handle, color, static_cast<float>(width), pos);
	}

	void container::draw_text_line(html::uint_ptr hdc, const html::text_line& line)
	{
		if(draw_context* ctx = painted_ctx_of(hdc)) paint_text_line(*ctx, m_parts->clips, line);
	}

	html::pixel_t container::pt_to_px(float pt) const
	{
		return {static_cast<float>(pt * get_screen_dpi() / 72.0)};
	}

	html::pixel_t container::get_default_font_size() const
	{
		return pt_to_px(12);
	}

	const char* container::get_default_font_name() const
	{
		return "Times New Roman";
	}

	void container::transform_text(std::string& text, html::text_transform tt)
	{
		if(!text.empty() && tt != html::text_transform_none) text = transformed_text(text, tt);
	}

	std::string container::resolve_color(const std::string& color) const
	{
		return system_color(color);
	}

	void container::draw_list_marker(html::uint_ptr hdc, const html::list_marker& marker)
	{
		draw_context* ctx = painted_ctx_of(hdc);
		if(!ctx) return;

		if(marker.image.empty())
		{
			paint_list_marker(*ctx, m_parts->clips, marker);
			return;
		}

		std::string url;
		make_url(marker.image.c_str(), marker.baseurl, url);

		const image_ptr img = get_image(url);
		const draw::bitmap_ptr bitmap = img ? img->bitmap(ctx->dc()) : nullptr;
		if(!bitmap) return;

		m_parts->clips.sync(*ctx);
		ctx->dc().draw_bitmap(*bitmap, render::rect(marker.pos.x, marker.pos.y, img->width(), img->height()));
	}

	void container::get_image_size(const char* src, const char* baseurl, html::size& sz)
	{
		std::string url;
		make_url(src, baseurl, url);
		const image_ptr img = get_image(url);
		sz.width = img ? img->width() : 0;
		sz.height = img ? img->height() : 0;
	}

	bool container::image_has_ratio_only(const char* src, const char* baseurl)
	{
		std::string url;
		make_url(src, baseurl, url);
		const image_ptr img = get_image(url);
		return img && img->ratio_only;
	}

	void container::draw_image(html::uint_ptr hdc, const html::background_layer& layer, const std::string& url, const std::string& base_url)
	{
		draw_context* ctx = painted_ctx_of(hdc);
		if(!ctx || url.empty() || (layer.clip_box.width == 0_px && layer.clip_box.height == 0_px)) return;

		std::string full_url;
		make_url(url.c_str(), base_url.c_str(), full_url);
		m_parts->images.draw(*ctx, layer, get_image(full_url));
	}

	void container::draw_svg(html::uint_ptr hdc, const std::shared_ptr<html::svg_picture>& picture, const html::background_layer& layer)
	{
		draw_context* ctx = painted_ctx_of(hdc);
		if(ctx && picture) m_parts->images.draw(*ctx, layer, image_of(picture));
	}

	void container::draw_image_slice(html::uint_ptr hdc, const std::string& url, const std::string& base_url, const html::position& src,
	                                 const html::position& dst, const html::position& clip, int image_rendering)
	{
		draw_context* ctx = painted_ctx_of(hdc);
		if(!ctx || url.empty() || src.width <= 0_px || src.height <= 0_px || dst.width <= 0_px || dst.height <= 0_px) return;

		std::string full_url;
		make_url(url.c_str(), base_url.c_str(), full_url);
		m_parts->images.draw_slice(*ctx, get_image(full_url), src, dst, clip, image_rendering);
	}

	void container::draw_solid_fill(html::uint_ptr hdc, const html::background_layer& layer, const html::web_color& color)
	{
		if(draw_context* ctx = painted_ctx_of(hdc)) paint_solid_fill(*ctx, m_parts->clips, layer, color);
	}

	void container::draw_linear_gradient(html::uint_ptr hdc, const html::background_layer& layer,
	                                     const html::background_layer::linear_gradient& gradient)
	{
		if(draw_context* ctx = painted_ctx_of(hdc)) paint_linear_gradient(*ctx, m_parts->clips, layer, gradient);
	}

	void container::draw_radial_gradient(html::uint_ptr hdc, const html::background_layer& layer,
	                                     const html::background_layer::radial_gradient& gradient)
	{
		if(draw_context* ctx = painted_ctx_of(hdc)) paint_radial_gradient(*ctx, m_parts->clips, layer, gradient);
	}

	void container::draw_conic_gradient(html::uint_ptr hdc, const html::background_layer& layer,
	                                    const html::background_layer::conic_gradient& gradient)
	{
		if(draw_context* ctx = painted_ctx_of(hdc)) paint_conic_gradient(*ctx, m_parts->clips, layer, gradient);
	}

	void container::draw_borders(html::uint_ptr hdc, const html::borders& borders, const html::position& draw_pos, bool /*root*/)
	{
		if(draw_context* ctx = painted_ctx_of(hdc)) paint_borders(*ctx, m_parts->clips, borders, draw_pos);
	}

	void container::draw_box_shadow(html::uint_ptr hdc, const html::box_shadow& shadow, const html::position& box,
	                                const html::border_radiuses& radius)
	{
		if(draw_context* ctx = painted_ctx_of(hdc)) paint_box_shadow(*ctx, m_parts->clips, shadow, box, radius);
	}

	void container::draw_media(html::uint_ptr hdc, html::media_player* player, const html::position& pos)
	{
		draw_context* ctx = ctx_of(hdc);
		if(!ctx) return;

		// a composited video's overlay starts after its frame
		if(ctx->skip_until)
		{
			if(ctx->skip_until == player) ctx->skip_until = nullptr;
			return;
		}

		auto* video = dynamic_cast<yurba::display::video_source*>(player);
		if(!video || !video->frame_ready()) return;

		m_parts->clips.sync(*ctx);
		draw::draw_video(ctx->dc(), *video, render::rect(pos));
	}

	void container::fill_rect(html::uint_ptr hdc, const html::position& pos, const html::web_color& color)
	{
		if(draw_context* ctx = ctx_of(hdc)) paint_rect(*ctx, m_parts->clips, pos, color);
	}

	void container::set_clip(const html::position& pos, const html::border_radiuses& bdr_radius)
	{
		m_parts->clips.push(pos, bdr_radius);
	}

	void container::set_clip_shape(const html::clip_shape& shape)
	{
		m_parts->clips.push_shape(shape);
	}

	void container::del_clip()
	{
		m_parts->clips.pop();
	}

	void container::push_layer(html::uint_ptr hdc, float opacity, const html::transform_matrix* transform, bool masked,
	                           const html::position* bounds, int blend_mode)
	{
		if(draw_context* ctx = ctx_of(hdc)) m_parts->layers.push(*ctx, opacity, transform, masked, bounds, blend_mode);
	}

	void container::begin_mask(html::uint_ptr hdc)
	{
		if(draw_context* ctx = ctx_of(hdc)) m_parts->layers.begin_mask(*ctx);
	}

	void container::set_mask_composite(html::uint_ptr hdc, int op)
	{
		if(draw_context* ctx = ctx_of(hdc)) m_parts->layers.set_mask_composite(*ctx, op);
	}

	void container::pop_layer(html::uint_ptr hdc)
	{
		if(draw_context* ctx = ctx_of(hdc)) m_parts->layers.pop(*ctx);
	}

	html::layer_cache container::begin_cached_layer(html::uint_ptr hdc, const void* key, uint64_t version, const html::position& bounds,
	                                                float opacity, const html::transform_matrix* transform)
	{
		draw_context* ctx = painted_ctx_of(hdc);
		if(!ctx) return html::layer_cache_none;

		return m_parts->kept_layers.begin(*ctx, key, version, bounds, opacity, transform);
	}

	void container::end_cached_layer(html::uint_ptr hdc)
	{
		if(draw_context* ctx = ctx_of(hdc)) m_parts->kept_layers.end(*ctx);
	}

	html::uint_ptr container::push_filter(html::uint_ptr hdc, const html::css_filter& filter, const html::position& bounds, const void* key,
	                                      uint64_t version, html::filter_draw& draw)
	{
		draw_context* ctx = ctx_of(hdc);
		draw = ctx ? m_parts->layers.push_filter(*ctx, filter, bounds, key, version) : html::filter_draw_clip;
		return hdc;
	}

	void container::pop_filter(html::uint_ptr hdc, html::uint_ptr /*filter_hdc*/)
	{
		if(draw_context* ctx = ctx_of(hdc)) m_parts->layers.pop_filter(*ctx);
	}

	void container::draw_backdrop_filter(html::uint_ptr hdc, const html::css_filter& filter, const html::background_layer& layer)
	{
		if(draw_context* ctx = painted_ctx_of(hdc)) paint_backdrop_filter(*ctx, m_parts->clips, m_parts->pool, filter, layer);
	}

	std::shared_ptr<draw::image> container::filter_image(draw::context& dc, const std::shared_ptr<draw::image>& input,
	                                                     const html::css_filter& filter, double scale)
	{
		return render::filter_image(dc, input, filter, scale);
	}

	html::uint_ptr container::canvas_create(int width, int height)
	{
		return m_parts->canvases.create(width, height);
	}

	void container::canvas_destroy(html::uint_ptr id)
	{
		m_parts->canvases.destroy(id);
	}

	void container::canvas_op(html::uint_ptr id, const html::canvas_call& call)
	{
		m_parts->canvases.run(id, call);
	}

	bool container::canvas_read(html::uint_ptr id, int x, int y, int width, int height, std::vector<unsigned char>& pixels)
	{
		return m_parts->canvases.read(id, x, y, width, height, pixels);
	}

	bool container::canvas_write(html::uint_ptr id, int x, int y, int width, int height, const unsigned char* pixels)
	{
		return m_parts->canvases.write(id, x, y, width, height, pixels);
	}

	void container::draw_canvas(html::uint_ptr hdc, html::uint_ptr id, const html::position& pos)
	{
		draw_context* ctx = painted_ctx_of(hdc);
		const draw::bitmap_ptr bitmap = ctx ? canvas_bitmap(id) : nullptr;
		if(!bitmap) return;

		m_parts->clips.sync(*ctx);
		ctx->dc().draw_bitmap(*bitmap, render::rect(pos));
	}

	double container::canvas_text_width(html::uint_ptr id, const std::string& text)
	{
		canvas* c = m_parts->canvases.find(id);
		return c ? c->text_width(text) : 0;
	}

	bool container::canvas_query(html::uint_ptr id, html::canvas_query_code query, const html::canvas_call& call, std::vector<double>& out)
	{
		// asked without a canvas too; out stays as it is when the text is no color
		if(query == html::canvas_query_color)
		{
			html::web_color color;
			if(canvas::parse_color(*this, call.text, color))
				out = {double(color.red), double(color.green), double(color.blue), double(color.alpha)};
			return true;
		}

		canvas* c = m_parts->canvases.find(id);
		return c && c->query(query, call, out);
	}

	// PNG with straight alpha, JPEG over black
	bool container::canvas_encode(html::uint_ptr id, const std::string& type, double quality, std::string& out)
	{
		const canvas* c = m_parts->canvases.find(id);
		if(!c) return false;

		const int width = c->width();
		const int height = c->height();
		std::vector<unsigned char> pixels;
		if(!canvas_read(id, 0, 0, width, height, pixels)) return false;

		return encode_image(pixels.data(), width, height, UINT(width) * 4, type == "image/jpeg", quality, out);
	}

	// createImageBitmap(Blob) in a worker, which has no <img> to decode with
	html::uint_ptr container::canvas_decode(const std::string& data, const std::string& type, int& width, int& height)
	{
		const image_ptr img = decode_image(data, type, "");
		if(!img || img->width() <= 0 || img->height() <= 0) return 0;

		const uint32_t* pixels = img->pixels();
		if(!pixels || !img->pixel_bytes()) return 0;

		const html::uint_ptr id = canvas_create(img->width(), img->height());
		if(!id) return 0;

		if(!canvas_write(id, 0, 0, img->width(), img->height(), reinterpret_cast<const unsigned char*>(pixels)))
		{
			canvas_destroy(id);
			return 0;
		}

		width = img->width();
		height = img->height();
		return id;
	}

	void container::canvas_renew(html::uint_ptr id)
	{
		m_parts->canvases.renew(id);
	}

	std::shared_ptr<void> container::canvas_share(html::uint_ptr id, int width, int height)
	{
		return m_parts->canvases.share(id, width, height);
	}

	bool container::canvas_take(html::uint_ptr id, const std::shared_ptr<void>& copy)
	{
		return m_parts->canvases.take(id, copy);
	}

	void container::set_canvas_sink(std::shared_ptr<canvas_sink> sink)
	{
		m_parts->canvases.set_sink(std::move(sink));
	}

	void container::canvas_glyphs(html::uint_ptr id, bool fill, const render::glyph_text& glyphs, double left, double baseline,
	                              double scale, double width, double ascent, double descent)
	{
		if(canvas* c = m_parts->canvases.find(id)) c->draw_glyphs(glyphs, {fill, left, baseline, scale, width, ascent, descent});
	}

	draw::bitmap_ptr container::canvas_bitmap(html::uint_ptr id)
	{
		canvas* c = m_parts->canvases.find(id);
		return c ? c->finished_bitmap() : nullptr;
	}

	draw::bitmap_ptr container::canvas_snapshot(html::uint_ptr id)
	{
		canvas* c = m_parts->canvases.find(id);
		return c ? c->snapshot() : nullptr;
	}

	std::shared_ptr<html::element> container::create_element(const char*, const html::string_map&, const std::shared_ptr<html::document>&)
	{
		return nullptr;
	}

	void container::get_media_features(html::media_features& media) const
	{
		html::position viewport;
		get_viewport(viewport);

		media.type = html::media_type_screen;
		media.width = viewport.width;
		media.height = viewport.height;
		media.device_width = get_screen_width();
		media.device_height = get_screen_height();
		media.color = 8;
		media.monochrome = 0;
		media.color_index = 256;
		media.resolution = 96;
		read_system_media(media);
	}

	void container::get_language(std::string& language, std::string& culture) const
	{
		language = "en";
		culture = "";
	}

	void container::link(const std::shared_ptr<html::document>&, const html::element::ptr&)
	{
	}

	void container::make_url(const char* url, const char*, std::string& out)
	{
		out = url;
	}

	image_ptr container::get_image(const std::string&)
	{
		return nullptr;
	}

	// CSS px; HiDPI scaling happens when drawing
	double container::get_screen_dpi() const
	{
		return 96;
	}

	int container::get_screen_width() const
	{
		return GetSystemMetrics(SM_CXSCREEN);
	}

	int container::get_screen_height() const
	{
		return GetSystemMetrics(SM_CYSCREEN);
	}

	void container::draw_document(html::uint_ptr hdc, container& child, const html::document::ptr& doc, const html::position& box,
	                              const html::position* clip, html::pixel_t x, html::pixel_t y)
	{
		if(!doc) return;

		clip_stack& clips = child.m_parts->clips;
		if(const auto area = clipped(box, clip))
		{
			clips = m_parts->clips;
			clips.push(box, {});

			// its fixed boxes stay with the box the frame shows
			doc->set_fixed_origin(box.x, box.y);
			doc->draw(hdc, x, y, &*area);
			doc->set_fixed_origin(0, 0);
		}
		clips = {};
	}

	std::shared_ptr<html::display_list> container::record_document(const html::document::ptr& doc, const html::position& box,
	                                                               const html::position* clip, html::pixel_t x, html::pixel_t y)
	{
		const auto area = clipped(box, clip);
		if(!doc || !area) return nullptr;

		doc->set_fixed_origin(box.x, box.y);
		auto list = doc->record(x, y, &*area);
		doc->set_fixed_origin(0, 0);
		return list;
	}

	void container::trim_layer_cache()
	{
		m_parts->kept_layers.trim();
		m_parts->filters.trim();
		draw::device::get().drop_unused(3000);
	}

	void container::release_caches()
	{
		m_parts->kept_layers.clear();
		draw::device::get().drop_unused(0);
		m_parts->images.clear_textures();
		m_parts->pool.clear();
	}

	void container::trim_idle()
	{
		m_parts->pool.clear();
		m_parts->images.trim_textures();
		trim_layer_cache();
	}

	std::string container::gpu_cache_report()
	{
		const parts& p = *m_parts;

		auto mb = [](uint64_t pixels)
		{
			return static_cast<double>(pixels) * 4 / 1048576.0;
		};

		char text[200];
		snprintf(text, sizeof text, "layer cache %zu %.1f MB, group pool %zu %.1f MB, slices %zu %.1f MB", p.kept_layers.count(),
		         mb(p.kept_layers.pixels()), p.pool.count(), mb(p.pool.pixels()), p.images.slice_count(), mb(p.images.slice_pixels()));
		return text;
	}
} // namespace yurba::html::render
