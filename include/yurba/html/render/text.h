#pragma once
#include <yurba/html/render/base.h>
#include <yurba/html/sfnt.h>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace yurba::html::render
{
	class font_context;

	struct face
	{
			ComPtr<IDWriteFontFace3> font_face;
			bool color = false;
			DWRITE_FONT_METRICS1 metrics{};
			// web font data; DirectWrite's streams share it
			std::shared_ptr<const std::string> data;
	};

	using face_ptr = std::shared_ptr<face>;

	struct web_face
	{
			face_ptr face;
			// the file itself is bold
			bool bold = false;
			bool italic = false;
			// still downloading (defer_web_fonts): ask again later
			bool deferred = false;
	};

	// Lets a thread style without waiting for web font files: a missing file downloads in the background and the fallback is
	// used meanwhile; urls and families collect what was skipped (wait_web_fonts, then restyle those families). Null ends it.
	// Used for the document thread's first styling.
	struct web_font_deferral
	{
			std::vector<std::string> urls;
			std::set<std::string> families;
	};

	void defer_web_fonts(web_font_deferral* deferral);
	// this thread's deferral, to put back after a nested one
	web_font_deferral* deferred_web_fonts();
	// false if some are still downloading at the deadline
	bool wait_web_fonts(font_context& ctx, const std::vector<std::string>& urls, int timeout_ms);

	struct font_source
	{
			// runs when one of its characters is first drawn
			std::function<web_face()> loader;
			// empty = all
			std::vector<std::pair<uint32_t, uint32_t>> unicode_range;
			bool synthetic_bold = false;
			bool synthetic_italic = false;
			// its family's place in the font-family list
			int order = 0;
	};

	// a system family of the font-family list and its place there
	struct font_family_entry
	{
			int order = 0;
			std::wstring name;
	};

	struct font_metrics
	{
			// CSS px, each part rounded in device px as Chrome does (whole numbers at a device scale of 1)
			double height = 0;
			double ascent = 0;
			double descent = 0;
			// unrounded, as Blink's ex and ch units
			double x_height = 0;
			double ch_width = 0;
			// px below the baseline
			double underline_position = 0;
			double underline_thickness = 1;
			// px above the baseline
			double strike_position = 0;
			double strike_thickness = 1;
			// canvas TextMetrics: ascent/descent without the line gap, em box in 1/64 px
			double font_ascent = 0;
			double font_descent = 0;
			double em_ascent = 0;
			double em_descent = 0;
	};

	// A loader of font files kept in memory that lets a file go once nothing uses it (DirectWrite's own in-memory loader never
	// does). The caller registers it with DirectWrite; memory_loader_add gives the key for CreateCustomFontFileReference, valid
	// while the caller holds data.
	ComPtr<IDWriteFontFileLoader> new_memory_loader();
	uint64_t memory_loader_add(IDWriteFontFileLoader* loader, const std::shared_ptr<const std::string>& data);

	struct glyph_run_data
	{
			ComPtr<IDWriteFontFace3> face;
			// the face has color glyphs
			bool color = false;
			float em = 0;
			UINT8 bidi = 0;
			// the run's start from the text's start
			double x = 0;
			float width = 0;
			std::vector<UINT16> glyphs;
			std::vector<float> advances;
			std::vector<DWRITE_GLYPH_OFFSET> offsets;
	};

	// underline and line-through of a text, from the font's settings and metrics
	struct text_lines
	{
			bool underline = false;
			bool strikeout = false;
			bool under = false;
			float thickness = 0;
			float offset = std::numeric_limits<float>::quiet_NaN();
			double underline_position = 0;
			double underline_thickness = 1;
			double strike_position = 0;
			double strike_thickness = 1;
			double descent = 0;

			// baseline at (x, y)
			void draw(draw::context& dc, const draw::paint& p, double x, double y, float width) const;
	};

	// Text shaped into glyph runs, drawn without the font that shaped it (in the GPU process, see YurbaBrowser's
	// docs/04-architecture/20-gpu-process.md). font::draw draws the same runs the same way.
	struct glyph_text
	{
			// the baseline is this far above the bottom of the text's box
			double descent = 0;
			float width = 0;
			std::vector<glyph_run_data> runs;
			text_lines lines;

			// baseline at (x, y); color is for glyphs that need a solid color
			void draw(draw::context& dc, const draw::paint& p, double x, double y, const draw::color& color) const;
			std::optional<draw::path> outline(double x, double y) const;
	};

	// While one lives on a thread, the font handles container::draw_text and draw_text_stroke get there are glyph_text pointers
	// (text drawn in another process), not font pointers.
	struct glyph_fonts_scope
	{
		public:
			glyph_fonts_scope();
			~glyph_fonts_scope();
			glyph_fonts_scope(const glyph_fonts_scope&) = delete;
			glyph_fonts_scope& operator=(const glyph_fonts_scope&) = delete;

			static bool active();

		private:
			bool m_before;
	};

	// A list of faces: the font-family list's @font-face and system fonts in list order, the standard font, then
	// IDWriteFontFallback (Blink's order).
	class font
	{
		public:
			// families: the list's installed system families in order (the first is the primary font), then the standard font;
			// characters none of them has go to the system fallback
			font(font_context& ctx, const std::vector<font_source>& web_fonts, const std::vector<font_family_entry>& families, float size,
			     int weight, bool italic, bool underline, bool strikeout, DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL,
			     double device_scale = 1);
			~font();
			font(const font&) = delete;
			font& operator=(const font&) = delete;

			void set_letter_spacing(double spacing) { m_letter_spacing = spacing; }

			void set_word_spacing(double spacing) { m_word_spacing = spacing; }

			// px; thickness 0 and offset NaN mean the font's
			void set_underline(float thickness, float offset, bool under)
			{
				m_underline_thickness = thickness;
				m_underline_offset = offset;
				m_underline_under = under;
			}

			// "kern=0,smcp=1"; set before first use
			void set_features(const std::string& features);

			double text_width(const char* utf8);
			// the largest ascent and descent (each with its half of the line gap) over the fonts drawing the text; false when no
			// fallback font reaches past the primary font's
			bool used_extent(const char* utf8, double& ascent, double& descent);
			// baseline at y; color is for glyphs that need a solid color
			void draw(draw::context& dc, const draw::paint& p, double x, double y, const char* utf8, const draw::color& color);
			// baseline at (0, 0); false if there's no ink
			bool ink_bounds(const char* utf8, double& left, double& top, double& right, double& bottom);
			// baseline at (x, y)
			std::optional<draw::path> outline(double x, double y, const char* utf8);
			// the runs draw() would draw, for drawing elsewhere
			void glyphs(const char* utf8, glyph_text& out);
			text_lines lines() const;

			const font_metrics& metrics() const { return m_metrics; }

			float size() const { return m_size; }

			void cache_stats(size_t& entries, size_t& bytes);

		private:
			struct run
			{
					face* fc = nullptr;
					UINT8 bidi_level = 0;
					std::vector<UINT16> glyphs;
					std::vector<float> advances;
					std::vector<DWRITE_GLYPH_OFFSET> offsets;
					float width = 0;
			};

			struct shaped
			{
					std::vector<run> runs;
					float width = 0;
			};

			struct web_entry
			{
					font_source src;
					web_face loaded;
					bool tried = false;

					// asked for every character: inline
					bool covers(uint32_t ch) const
					{
						if(src.unicode_range.empty()) return true;

						for(const auto& r : src.unicode_range)
						{
							if(ch >= r.first && ch <= r.second) return true;
						}
						return false;
					}
			};

			struct system_entry
			{
					int order = 0;
					std::wstring name;
					face_ptr fc;
					bool tried = false;
			};

			struct characters;

			font_context& m_ctx;
			std::mutex m_lock;
			std::wstring m_family;
			float m_size;
			// device px per CSS px: metrics round in device px
			double m_device_scale = 1;
			DWRITE_FONT_WEIGHT m_weight;
			DWRITE_FONT_STYLE m_style;
			DWRITE_FONT_STRETCH m_stretch = DWRITE_FONT_STRETCH_NORMAL;
			std::vector<DWRITE_FONT_FEATURE> m_features;
			double m_letter_spacing = 0;
			double m_word_spacing = 0;
			bool m_underline;
			bool m_strikeout;
			float m_underline_thickness = 0;
			float m_underline_offset = std::numeric_limits<float>::quiet_NaN();
			bool m_underline_under = false;

			// the family list's first system font
			face_ptr m_primary;
			int m_primary_order = 0;
			// the list's later system fonts, then the standard font
			std::vector<system_entry> m_more;
			std::vector<web_entry> m_web;
			// loaded on use
			face_ptr m_emoji;
			bool m_emoji_tried = false;
			// U+007F: Chrome's fallback gives SimSun
			face_ptr m_del;
			bool m_del_tried = false;
			// the printable ASCII characters the primary font has (bit per code), read on first use
			uint64_t m_ascii_have[2] = {0, 0};
			bool m_ascii_known = false;

			font_metrics m_metrics;
			std::unordered_map<std::string, shaped> m_shaped;
			std::unordered_map<std::string, float> m_widths;
			// some of them were made without a web font file still downloading, when web_loads was this
			bool m_provisional = false;
			uint64_t m_provisional_at = 0;

			// font.cpp
			face* web_face_at(size_t index);
			bool primary_has(UINT32 ch) const;
			bool ascii_falls_back(const char* utf8);
			void load_metrics();
			face* metrics_face();
			void load_guessed_metrics();
			void load_em_box(const face& fc);
			// ascent and descent with the line gap's halves in CSS px; ascent, descent and line gap are rounded in device px, as
			// Blink rounds them in a font made at the zoomed size; font_*: without the line gap
			void rounded_extent(const DWRITE_FONT_METRICS1& dm, double& ascent, double& descent, double* font_ascent = nullptr,
			                    double* font_descent = nullptr) const;

			// font_shaping.cpp
			// forgets the provisional texts once a file has arrived
			void drop_provisional();
			const shaped& get_shaped(const std::string& text);
			void shape(const std::wstring& text, shaped& out);
			void shape_run(const wchar_t* text, UINT32 len, face* fc, shaped& out);
			void shape_piece(const wchar_t* text, UINT32 len, const DWRITE_SCRIPT_ANALYSIS& script, UINT8 level, face* fc, UINT16 space,
			                 shaped& out);
			void pick_special_faces(characters& c);
			void pick_listed_faces(characters& c);
			void pick_fallback_faces(characters& c);
			// the face for the characters from i to j, and in end where its part of them ends (a place in the text)
			face* script_face(const characters& c, size_t i, size_t j, UINT32& end);
			face* system_fallback_face(const characters& c, size_t i, UINT32& end);
	};

	// Folder for variable font instances kept between runs (empty = off). Call before the first page.
	void set_font_instance_cache(const std::wstring& dir, uint64_t max_bytes = 64ull << 20);
	// deletes the stored instances; the fonts already made stay in use
	void clear_font_instance_cache();

	// shared by pages and the browser UI
	class font_context
	{
		public:
			// any thread; must not hold a page, since fonts outlive pages
			using file_loader = std::function<bool(const std::string& url, std::string& sfnt)>;

			explicit font_context(file_loader loader);
			~font_context();
			font_context(const font_context&) = delete;
			font_context& operator=(const font_context&) = delete;

			bool load_file(const std::string& url, std::string& sfnt) const { return m_loader && m_loader(url, sfnt); }

			face_ptr system_face(const std::wstring& family, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style,
			                     DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL);
			bool is_installed(const std::wstring& family);
			face_ptr font_face(IDWriteFont* font);
			// the data lives as long as the face
			face_ptr memory_face(std::shared_ptr<const std::string> sfnt, DWRITE_FONT_SIMULATIONS simulations);

			IDWriteFontCollection* system_fonts() const { return m_system.Get(); }

			IDWriteFontFallback* fallback() const { return m_fallback.Get(); }

			IDWriteTextAnalyzer1* analyzer() const { return m_analyzer.Get(); }

			// Guarded by web_lock, but downloads run without it (pending; others wait on web_loaded).
			// A loaded file never changes and is never removed.
			struct web_font_file
			{
					bool loaded = false;
					bool pending = false;
					std::shared_ptr<const std::string> sfnt;
					std::vector<sfnt::axis> axes;
			};

			// instance: built from a variable font; at most max_web_instances are kept
			struct cached_web_face
			{
					web_face wf;
					uint64_t used = 0;
					bool instance = false;
			};

			static constexpr size_t max_web_instances = 48;
			std::map<std::string, web_font_file> web_files;
			// by URL, variation and synthesis
			std::map<std::string, cached_web_face> web_faces;
			uint64_t web_clock = 0;
			std::recursive_mutex web_lock;
			std::condition_variable_any web_loaded;
			// downloads finished
			std::atomic<uint64_t> web_loads{0};
			// web_lock held
			void trim_web_instances();
			void forget_failed_web_fonts();
			std::string memory_report();

			// Refcounted document fonts; up to max_unused_fonts unreferenced ones are kept. The functions below need cache_lock.
			struct cached_font
			{
					std::shared_ptr<render::font> font;
					int refs = 0;
					std::list<std::string>::iterator unused;
			};

			static constexpr size_t max_unused_fonts = 64;
			std::mutex cache_lock;
			std::map<std::string, cached_font> cache;
			std::unordered_map<const font*, std::string> keys;
			std::list<std::string> unused;
			font* acquire(const std::string& key);
			font* add(const std::string& key, const std::shared_ptr<font>& made);
			void release(const font* used);

		private:
			file_loader m_loader;
			ComPtr<IDWriteFontCollection> m_system;
			ComPtr<IDWriteFontFallback> m_fallback;
			ComPtr<IDWriteTextAnalyzer1> m_analyzer;
			ComPtr<IDWriteFontFileLoader> m_memory_loader;
			std::mutex m_faces_lock;
			std::map<std::wstring, bool> m_installed;
			// by family, weight and style
			std::map<std::wstring, face_ptr> m_system_faces;
			// fallback fonts
			std::map<IDWriteFontFace*, face_ptr> m_font_faces;

			void add_extra_fonts(IDWriteFactory5& factory, const std::wstring& files);
	};
} // namespace yurba::html::render
