#pragma once
#include <yurba/html/render/base.h>
#include <yurba/html/render/draw_context.h>
#include <yurba/html/render/image.h>
#include <yurba/html/render/text.h>
#include <memory>
#include <string>
#include <vector>

namespace yurba::html::render
{
	// A document's fonts, drawing and canvases. The host derives from it and gives the images and the rest of the page.
	class container : public html::document_container
	{
		public:
			// With a GPU process the canvases are drawn there. A canvas made while a sink is set keeps only its state here
			// (for queries, and to lay out its text); its ops, pixels and reads go to the sink. Set before the first canvas.
			struct canvas_sink
			{
					virtual ~canvas_sink() = default;
					virtual bool create(html::uint_ptr canvas, int width, int height) = 0;
					virtual void destroy(html::uint_ptr canvas) = 0;
					// every op but fill_text and stroke_text, as the page made it
					virtual void op(html::uint_ptr canvas, const html::canvas_call& call) = 0;
					// fill_text or stroke_text laid out here: see canvas_glyphs
					virtual void text(html::uint_ptr canvas, bool fill, const render::glyph_text& glyphs, double left, double baseline,
					                  double scale, double width, double ascent, double descent) = 0;
					virtual bool read(html::uint_ptr canvas, int x, int y, int width, int height, std::vector<unsigned char>& pixels) = 0;
					virtual bool write(html::uint_ptr canvas, int x, int y, int width, int height, const unsigned char* pixels) = 0;
					// canvas_share
					virtual std::shared_ptr<void> share(html::uint_ptr canvas, int width, int height) = 0;
					virtual bool take(html::uint_ptr canvas, const std::shared_ptr<void>& copy) = 0;
			};

			struct layer_cache_stats
			{
					uint64_t drawn = 0;
					uint64_t recorded = 0;
					uint64_t none = 0;
			};

			explicit container(std::shared_ptr<render::font_context> fonts);
			~container() override;

			// fonts and text
			html::uint_ptr create_font(const html::font_description& descr, const html::document* doc, html::font_metrics* fm) override;
			// create_font for canvas text, whose metrics round in CSS px at any device scale (Chrome's canvas font isn't zoomed)
			html::uint_ptr create_canvas_font(const html::font_description& descr, const html::document* doc, html::font_metrics* fm);
			void delete_font(html::uint_ptr handle) override;
			int web_font_state(const std::string& url) override;
			void web_font_data(const std::string& url, const std::string& data) override;
			int font_installed(const std::string& family) override;
			html::pixel_t text_width(const char* text, html::uint_ptr handle) override;
			bool text_used_extent(const char* text, html::uint_ptr handle, html::pixel_t& ascent, html::pixel_t& descent) override;
			void draw_text(html::uint_ptr hdc, const char* text, html::uint_ptr handle, html::web_color color,
			               const html::position& pos) override;
			void draw_text_stroke(html::uint_ptr hdc, const char* text, html::uint_ptr handle, html::web_color color, html::pixel_t width,
			                      const html::position& pos) override;
			void draw_text_line(html::uint_ptr hdc, const html::text_line& line) override;
			html::pixel_t pt_to_px(float pt) const override;
			html::pixel_t get_default_font_size() const override;
			const char* get_default_font_name() const override;
			void transform_text(std::string& text, html::text_transform tt) override;

			// boxes and images
			std::string resolve_color(const std::string& color) const override;
			void draw_list_marker(html::uint_ptr hdc, const html::list_marker& marker) override;
			void get_image_size(const char* src, const char* baseurl, html::size& sz) override;
			bool image_has_ratio_only(const char* src, const char* baseurl) override;
			void draw_image(html::uint_ptr hdc, const html::background_layer& layer, const std::string& url,
			                const std::string& base_url) override;

			bool can_draw_svg() const override { return true; }

			void draw_svg(html::uint_ptr hdc, const std::shared_ptr<html::svg_picture>& picture,
			              const html::background_layer& layer) override;
			void draw_image_slice(html::uint_ptr hdc, const std::string& url, const std::string& base_url, const html::position& src,
			                      const html::position& dst, const html::position& clip, int image_rendering) override;
			void draw_solid_fill(html::uint_ptr hdc, const html::background_layer& layer, const html::web_color& color) override;
			void draw_linear_gradient(html::uint_ptr hdc, const html::background_layer& layer,
			                          const html::background_layer::linear_gradient& gradient) override;
			void draw_radial_gradient(html::uint_ptr hdc, const html::background_layer& layer,
			                          const html::background_layer::radial_gradient& gradient) override;
			void draw_conic_gradient(html::uint_ptr hdc, const html::background_layer& layer,
			                         const html::background_layer::conic_gradient& gradient) override;
			void draw_borders(html::uint_ptr hdc, const html::borders& borders, const html::position& draw_pos, bool root) override;
			void draw_box_shadow(html::uint_ptr hdc, const html::box_shadow& shadow, const html::position& box,
			                     const html::border_radiuses& radius) override;
			void draw_media(html::uint_ptr hdc, html::media_player* player, const html::position& pos) override;

			// clips, layers and filters
			void set_clip(const html::position& pos, const html::border_radiuses& bdr_radius) override;
			void set_clip_shape(const html::clip_shape& shape) override;
			void del_clip() override;
			void push_layer(html::uint_ptr hdc, float opacity, const html::transform_matrix* transform, bool masked,
			                const html::position* bounds = nullptr, int blend_mode = 0) override;
			void begin_mask(html::uint_ptr hdc) override;
			void set_mask_composite(html::uint_ptr hdc, int op) override;
			void pop_layer(html::uint_ptr hdc) override;
			html::layer_cache begin_cached_layer(html::uint_ptr hdc, const void* key, uint64_t version, const html::position& bounds,
			                                     float opacity, const html::transform_matrix* transform) override;
			void end_cached_layer(html::uint_ptr hdc) override;
			html::uint_ptr push_filter(html::uint_ptr hdc, const html::css_filter& filter, const html::position& bounds, const void* key,
			                           uint64_t version, html::filter_draw& draw) override;
			void pop_filter(html::uint_ptr hdc, html::uint_ptr filter_hdc) override;
			void draw_backdrop_filter(html::uint_ptr hdc, const html::css_filter& filter, const html::background_layer& layer) override;

			// canvases
			html::uint_ptr canvas_create(int width, int height) override;
			void canvas_destroy(html::uint_ptr canvas) override;
			void canvas_op(html::uint_ptr canvas, const html::canvas_call& call) override;
			bool canvas_read(html::uint_ptr canvas, int x, int y, int width, int height, std::vector<unsigned char>& pixels) override;
			bool canvas_write(html::uint_ptr canvas, int x, int y, int width, int height, const unsigned char* pixels) override;
			void draw_canvas(html::uint_ptr hdc, html::uint_ptr canvas, const html::position& pos) override;
			double canvas_text_width(html::uint_ptr canvas, const std::string& text) override;
			bool canvas_query(html::uint_ptr canvas, html::canvas_query_code query, const html::canvas_call& call,
			                  std::vector<double>& out) override;
			bool canvas_encode(html::uint_ptr canvas, const std::string& type, double quality, std::string& out) override;
			html::uint_ptr canvas_decode(const std::string& data, const std::string& type, int& width, int& height) override;
			void canvas_renew(html::uint_ptr canvas) override;
			std::shared_ptr<void> canvas_share(html::uint_ptr canvas, int width, int height) override;
			bool canvas_take(html::uint_ptr canvas, const std::shared_ptr<void>& copy) override;

			void set_canvas_sink(std::shared_ptr<canvas_sink> sink);
			// The drawing side of canvas_sink::text: the glyphs drawn at left, baseline (canvas units), x scaled by scale
			// about left (maxWidth); width, ascent and descent bound what they touch.
			void canvas_glyphs(html::uint_ptr canvas, bool fill, const render::glyph_text& glyphs, double left, double baseline,
			                   double scale, double width, double ascent, double descent);
			// the bitmap draw_canvas draws (null: none); a container whose canvases are drawn on other threads gives a copy
			// (canvas_snapshot) under its own lock
			virtual draw::bitmap_ptr canvas_bitmap(html::uint_ptr canvas);
			// a copy of the canvas's pixels that later drawing leaves alone, made again only after a change
			draw::bitmap_ptr canvas_snapshot(html::uint_ptr canvas);

			// the rest of html::document_container
			std::shared_ptr<html::element> create_element(const char* tag_name, const html::string_map& attributes,
			                                              const std::shared_ptr<html::document>& doc) override;
			void get_media_features(html::media_features& media) const override;
			void get_language(std::string& language, std::string& culture) const override;
			void link(const std::shared_ptr<html::document>& doc, const html::element::ptr& el) override;

			// for the host to override
			virtual void make_url(const char* url, const char* basepath, std::string& out);

			virtual bool web_font_allowed(const std::string& /*url*/) const { return true; }

			virtual render::image_ptr get_image(const std::string& url);
			virtual double get_screen_dpi() const;
			virtual int get_screen_width() const;
			virtual int get_screen_height() const;

			// for controls the browser draws itself
			void fill_rect(html::uint_ptr hdc, const html::position& pos, const html::web_color& color);
			// clipped to box
			void draw_document(html::uint_ptr hdc, container& child, const html::document::ptr& doc, const html::position& box,
			                   const html::position* clip, html::pixel_t x, html::pixel_t y);
			// the same for a display list, which leaves the clip to the box to its user
			static std::shared_ptr<html::display_list> record_document(const html::document::ptr& doc, const html::position& box,
			                                                           const html::position* clip, html::pixel_t x, html::pixel_t y);

			// called after a frame
			void trim_layer_cache();
			// when the page is hidden
			void release_caches();
			// between drawings, after a quiet while: spare group bitmaps go, and cached layers and shadows not used lately
			void trim_idle();
			std::string gpu_cache_report();

			render::font_context& fonts() { return *m_fonts; }

			// lengths are CSS px times scale; any thread
			static std::shared_ptr<draw::image> filter_image(draw::context& dc, const std::shared_ptr<draw::image>& input,
			                                                 const html::css_filter& filter, double scale);

			static bool skipping(html::uint_ptr hdc)
			{
				const auto* ctx = reinterpret_cast<const render::draw_context*>(hdc);
				return ctx && ctx->skip_until;
			}

			// false: never ClearType, for web platform tests
			static inline bool lcd_text = true;

			layer_cache_stats m_layer_stats;

		protected:
			std::shared_ptr<render::font_context> m_fonts;

		private:
			struct parts;

			std::unique_ptr<parts> m_parts;
	};
} // namespace yurba::html::render
