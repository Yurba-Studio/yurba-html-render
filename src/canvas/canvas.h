#pragma once
#include "canvas_path.h"
#include <yurba/html/render/container.h>
#include <yurba/html/render/text.h>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace yurba::html::render
{
	class canvas_set;

	// A canvas: its 2D context's state, and its bitmap with a drawing context of its own. Drawing stays open until the bitmap
	// is read or drawn. One drawn elsewhere (container::canvas_sink) keeps only the state.
	class canvas
	{
		public:
			// a line of text placed, in canvas units
			struct text_line
			{
					bool fill = true;
					double left = 0;
					double baseline = 0;
					// in x, about left (maxWidth)
					double scale = 1;
					double width = 0;
					double ascent = 0;
					double descent = 0;
			};

			static bool parse_color(container& owner, const std::string& text, html::web_color& out);

			canvas(container& owner, canvas_set& others, int width, int height, bool remote);
			~canvas();
			canvas(const canvas&) = delete;
			canvas& operator=(const canvas&) = delete;

			int width() const { return m_width; }

			int height() const { return m_height; }

			bool remote() const { return m_remote; }

			// makes the device objects again if they are lost; false when remote
			bool ready();
			void run(const html::canvas_call& call);

			// fill_text or stroke_text of a remote canvas, laid out; false without a font
			bool lay_out_text(const html::canvas_call& call, text_line& line, glyph_text& glyphs);
			void draw_glyphs(const glyph_text& glyphs, const text_line& line);

			double text_width(const std::string& text);
			bool query(html::canvas_query_code query, const html::canvas_call& call, std::vector<double>& out);

			// with everything drawn; null if the device can't be used
			draw::bitmap_ptr finished_bitmap();
			draw::bitmap_ptr snapshot();
			// rows of width pixels; what lies outside the canvas is transparent
			bool read(int x, int y, int width, int height, std::vector<unsigned char>& pixels);
			bool write(int x, int y, int width, int height, const unsigned char* pixels);

		private:
			struct gradient_stop
			{
					double offset = 0;
					html::web_color color;
			};

			struct gradient
			{
					enum kind_t
					{
						linear,
						radial,
						conic
					} kind = linear;

					// conic: x0, y0 is the center
					double x0 = 0;
					double y0 = 0;
					double r0 = 0;
					double x1 = 0;
					double y1 = 0;
					double r1 = 0;
					double angle = 0;
					std::vector<gradient_stop> stops;
					uint64_t version = 0;

					// a conic one's colors, and what they were made for
					draw::bitmap_ptr image;
					POINT image_at = {};
					draw::matrix image_transform;
					float image_alpha = -1;
					uint64_t image_version = 0;
					uint64_t image_generation = 0;
			};

			struct pattern
			{
					bool repeat_x = true;
					bool repeat_y = true;
					// an image, or another canvas
					std::string url;
					html::uint_ptr source = 0;
					draw::matrix transform;
					draw::bitmap_ptr padded;
					// held, so a new bitmap at the same address is not taken for it
					draw::bitmap_ptr padded_of;
			};

			struct paint
			{
					// a gradient or a pattern; else the color
					bool gradient = false;
					html::uint_ptr gradient_id = 0;
					html::web_color color = html::web_color(0, 0, 0, 255);
			};

			struct font_state
			{
					std::string family = "sans-serif";
					double size = 10;
					int weight = 400;
					bool italic = false;
					double letter_spacing = 0;
					double word_spacing = 0;
					int kerning = 0;
					int stretch = 5;
					int caps = 0;
					int rendering = 0;
					std::string lang;

					bool operator==(const font_state&) const = default;

					std::string features() const;
					std::string key() const;
			};

			struct text_state
			{
					int align = 0;
					int baseline = 0;
					bool rtl = false;

					// from the given point to the text's left edge and to its baseline
					double left_offset(double width) const;
					double baseline_offset(const render::font_metrics& m) const;
			};

			struct state
			{
					paint fill;
					paint stroke;
					double alpha = 1;
					font_state font;
					text_state text;
					double line_width = 1;
					int cap = 0;
					int join = 0;
					double miter = 10;
					std::vector<float> dash;
					double dash_offset = 0;
					int composite = 0;
					draw::matrix transform;
					// how many of the clips are this state's
					size_t clips = 0;
					double shadow_blur = 0;
					double shadow_x = 0;
					double shadow_y = 0;
					html::web_color shadow_color = html::web_color(0, 0, 0, 0);
					html::css_filter filter;
					bool smoothing = true;
					// 0 low, 1 medium, 2 high
					int quality = 0;
			};

			// what drawImage draws, and its size in the page's units
			struct source_image
			{
					draw::bitmap_ptr bitmap;
					double width = 0;
					double height = 0;
			};

			// a clip, in bitmap px
			struct clip_part
			{
					// none: a rectangle
					std::optional<draw::path> shape;
					// what this and the earlier rectangles leave of the canvas
					draw::rect box;
			};

			using draw_function = std::function<void(draw::context&)>;
			using glyph_painter = std::function<void(draw::context&, const draw::paint&, const draw::color&)>;
			using outline_maker = std::function<std::optional<draw::path>()>;

			container& m_owner;
			canvas_set& m_others;
			int m_width;
			int m_height;
			bool m_remote;
			bool m_opaque = false;

			std::unique_ptr<draw::context> m_dc;
			uint64_t m_generation = 0;
			draw::bitmap_ptr m_bitmap;
			// for what needs a layer
			draw::bitmap_ptr m_scratch;
			// for what the clip can't be pushed for (draw_apart); m_mixed when shapes are nested
			draw::bitmap_ptr m_result;
			draw::bitmap_ptr m_mixed;
			// kept while nothing is drawn
			draw::bitmap_ptr m_snapshot;
			bool m_changed = true;
			// between begin_draw() and end_draw()
			bool m_open = false;

			state m_state;
			std::vector<state> m_saved;
			// the first m_pushed_clips are pushed on the context
			std::vector<clip_part> m_clips;
			size_t m_pushed_clips = 0;
			canvas_path m_path;

			// a remote canvas's path ops, not in m_path yet: they are needed here only for a query or a clip
			struct path_op
			{
					html::canvas_op_code op;
					double num[8];
					draw::matrix transform;
			};

			std::vector<path_op> m_later;
			// a Path2D, for the next op
			canvas_path m_other_path;
			std::map<html::uint_ptr, gradient> m_gradients;
			std::map<html::uint_ptr, pattern> m_patterns;

			html::uint_ptr m_font = 0;
			std::string m_font_key;
			font_state m_font_state;
			const html::document* m_font_doc = nullptr;

			// canvas.cpp: the drawing context and the state
			bool begin();
			void end();
			// changes the context's transform
			void push_clips();
			void pop_clips(size_t keep);
			draw::color clear_color() const;
			bool shape_clipped() const;
			bool make_bitmap(draw::bitmap_ptr& bitmap);
			void draw(const draw_function& op);
			bool has_shadow() const;
			bool needs_layer() const;
			// without a layer
			void draw_straight(const draw_function& op);
			bool draw_scratch(const draw_function& op);
			// onto: the target
			void composite_scratch(draw::bitmap& onto);
			// The canvas as op leaves it, drawn without the clip in a bitmap of its own, which then replaces the canvas within the
			// clip: for what changes pixels it doesn't paint over. op gets the bitmap, the target.
			void draw_apart(const std::function<void(draw::bitmap&)>& op);
			void composite_shadow(draw::image& image, draw::bitmap& onto);
			void composite(draw::image& image, draw::bitmap& onto);
			void blend(draw::image& image, int mode, draw::bitmap& onto);
			const canvas_path& path_for(const html::canvas_call& call) const;
			void save();
			void restore();
			void reset();
			void settle_path();
			void clip(const html::canvas_call& call);
			void set_opaque(bool opaque);
			void set_line_dash(const html::canvas_call& call);
			void set_shadow(const html::canvas_call& call);
			void set_filter(const std::string& text);

			// canvas_paint.cpp: fills and strokes
			void set_color(paint& p, const std::string& text);
			void set_gradient(paint& p, const html::canvas_call& call);
			void create_gradient(const html::canvas_call& call);
			void add_stop(const html::canvas_call& call);
			void create_pattern(const html::canvas_call& call);
			void set_pattern_transform(const html::canvas_call& call);
			bool is_conic(const paint& p) const;
			// area: the bitmap px to be painted (null: all)
			draw::paint brush_of(const paint& p, const draw::rect* area = nullptr);
			draw::paint gradient_brush(gradient& g, const draw::rect* area);
			bool pattern_brush(pattern& p, draw::paint& out);
			draw::bitmap_ptr padded_bitmap(pattern& p, const draw::bitmap_ptr& source, UINT pad_x, UINT pad_y);
			draw::bitmap_ptr conic_image(gradient& g, const draw::rect* area);
			static std::vector<uint32_t> gradient_colors(const std::vector<gradient_stop>& stops, double alpha, int count);
			// what glyphs that need one color get
			html::web_color solid_color(const paint& p) const;
			draw::stroke stroke_style() const;
			// back in the transform's space, so line width and brushes apply there
			std::optional<draw::path> user_geometry(const canvas_path& p, draw::fill_rule rule) const;
			void paint_path(const html::canvas_call& call);
			void paint_rect(const html::canvas_call& call);

			// canvas_text.cpp
			void set_font(const html::canvas_call& call);
			void set_text_style(const html::canvas_call& call);
			// doc gives @font-face fonts; null keeps the last one's
			render::font* font_for(const html::document* doc);
			void make_font(const html::document* doc);
			text_line place_text(const html::canvas_call& call, render::font& font) const;
			void draw_text(const html::canvas_call& call);
			void draw_line(const text_line& line, const glyph_painter& draw_text, const outline_maker& outline);
			bool measure_text(const html::canvas_call& call, std::vector<double>& out);

			// canvas_pixels.cpp
			void draw_image(const html::canvas_call& call);
			bool source_of(const html::canvas_call& call, source_image& out);
			bool canvas_source(html::uint_ptr id, source_image& out);
			bool media_source(html::media_player* media, source_image& out);
			void clear();
			void clear_pixels();
	};
} // namespace yurba::html::render
