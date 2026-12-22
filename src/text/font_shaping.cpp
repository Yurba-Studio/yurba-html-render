#include "web_fonts.h"
#include <yurba/html/codec.h>
#include <yurba/html/string_id.h>
#include <yurba/html/render/text.h>
#include <algorithm>
#include <climits>
#include <cwchar>

namespace yurba::html::render
{
	namespace
	{
		// lives on the stack, so refcounting is a no-op
		class text_analysis : public IDWriteTextAnalysisSource, public IDWriteTextAnalysisSink
		{
			public:
				struct script_segment
				{
						UINT32 pos;
						UINT32 len;
						DWRITE_SCRIPT_ANALYSIS sa;
				};

				std::vector<script_segment> scripts;
				std::vector<UINT8> levels;

				text_analysis(const wchar_t* text, UINT32 len) : levels(len, 0), m_text(text), m_len(len) {}

				HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** obj) override
				{
					if(riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteTextAnalysisSource))
					{
						*obj = static_cast<IDWriteTextAnalysisSource*>(this);
						return S_OK;
					}
					if(riid == __uuidof(IDWriteTextAnalysisSink))
					{
						*obj = static_cast<IDWriteTextAnalysisSink*>(this);
						return S_OK;
					}
					*obj = nullptr;
					return E_NOINTERFACE;
				}

				ULONG STDMETHODCALLTYPE AddRef() override { return 1; }

				ULONG STDMETHODCALLTYPE Release() override { return 1; }

				HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 pos, WCHAR const** text, UINT32* len) override
				{
					*text = pos < m_len ? m_text + pos : nullptr;
					*len = pos < m_len ? m_len - pos : 0;
					return S_OK;
				}

				HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 pos, WCHAR const** text, UINT32* len) override
				{
					const bool any = pos > 0 && pos <= m_len;
					*text = any ? m_text : nullptr;
					*len = any ? pos : 0;
					return S_OK;
				}

				DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override
				{
					return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
				}

				HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32 pos, UINT32* len, WCHAR const** locale) override
				{
					// the browser's locale, as Chrome passes its own to the system fallback: an empty one makes DirectWrite draw
					// Han characters with Yu Gothic, Chrome's get Microsoft YaHei
					*locale = L"en-us";
					*len = m_len > pos ? m_len - pos : 0;
					return S_OK;
				}

				HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32 pos, UINT32* len, IDWriteNumberSubstitution** subst) override
				{
					*subst = nullptr;
					*len = m_len > pos ? m_len - pos : 0;
					return S_OK;
				}

				HRESULT STDMETHODCALLTYPE SetScriptAnalysis(UINT32 pos, UINT32 len, DWRITE_SCRIPT_ANALYSIS const* sa) override
				{
					scripts.push_back({pos, len, *sa});
					return S_OK;
				}

				HRESULT STDMETHODCALLTYPE SetLineBreakpoints(UINT32, UINT32, DWRITE_LINE_BREAKPOINT const*) override { return S_OK; }

				HRESULT STDMETHODCALLTYPE SetBidiLevel(UINT32 pos, UINT32 len, UINT8, UINT8 resolved) override
				{
					for(UINT32 i = pos; i < pos + len && i < m_len; i++)
					{
						levels[i] = resolved;
					}
					return S_OK;
				}

				HRESULT STDMETHODCALLTYPE SetNumberSubstitution(UINT32, UINT32, IDWriteNumberSubstitution*) override { return S_OK; }

			private:
				const wchar_t* m_text;
				UINT32 m_len;
		};

		bool latin_analysis(IDWriteTextAnalyzer1* analyzer, DWRITE_SCRIPT_ANALYSIS& out)
		{
			static DWRITE_SCRIPT_ANALYSIS sa{};
			static const bool ok = [&]
			{
				text_analysis a(L"a", 1);
				if(FAILED(analyzer->AnalyzeScript(&a, 0, 1, &a)) || a.scripts.empty()) return false;

				sa = a.scripts[0].sa;
				return true;
			}();
			out = sa;
			return ok;
		}

		// drawn with the previous character's font
		bool joins_previous(uint32_t ch)
		{
			return (ch >= 0x0300 && ch <= 0x036F) || (ch >= 0x1AB0 && ch <= 0x1AFF) || (ch >= 0x1DC0 && ch <= 0x1DFF) ||
			       (ch >= 0x20D0 && ch <= 0x20FF) || (ch >= 0xFE00 && ch <= 0xFE0F) || (ch >= 0xFE20 && ch <= 0xFE2F) || ch == 0x200D ||
			       (ch >= 0x1F3FB && ch <= 0x1F3FF) || (ch >= 0xE0020 && ch <= 0xE007F) || (ch >= 0xE0100 && ch <= 0xE01EF);
		}

		// invisible format characters would draw as boxes; ZWJ and ZWNJ stay for shaping
		bool is_invisible(wchar_t ch)
		{
			return ch == 0x200B || ch == 0x200E || ch == 0x200F || (ch >= 0x202A && ch <= 0x202E) || (ch >= 0x2060 && ch <= 0x2064) ||
			       (ch >= 0x2066 && ch <= 0x2069) || ch == 0xFEFF;
		}

		// Blink's Windows table for scripts whose system fallback differs from Chrome's (read from Chrome 158)
		const wchar_t* chrome_script_font(uint32_t c)
		{
			if((c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0xF900 && c <= 0xFAFF) ||
			   (c >= 0x20000 && c <= 0x2FA1F))
				return L"Microsoft YaHei";
			if(c >= 0x0E00 && c <= 0x0E7F) return L"Tahoma";
			if((c >= 0x10A0 && c <= 0x10FF) || (c >= 0x2D00 && c <= 0x2D2F)) return L"Sylfaen";
			if((c >= 0x1780 && c <= 0x17FF) || (c >= 0x19E0 && c <= 0x19FF) || (c >= 0x0E80 && c <= 0x0EFF)) return L"Leelawadee UI";
			return nullptr;
		}

		bool has_glyph(const face& fc, UINT32 ch)
		{
			UINT16 glyph = 0;
			return SUCCEEDED(fc.font_face->GetGlyphIndices(&ch, 1, &glyph)) && glyph;
		}

		// A CJK "... UI" family is replaced by the one without UI, as in Chrome, which keeps Leelawadee UI and Nirmala UI.
		ComPtr<IDWriteFont> without_ui(IDWriteFontCollection* fonts, const ComPtr<IDWriteFont>& found)
		{
			ComPtr<IDWriteFontFamily> family;
			ComPtr<IDWriteLocalizedStrings> names;
			WCHAR name[128] = {};
			UINT32 index = 0;
			BOOL exists = FALSE;
			if(FAILED(found->GetFontFamily(&family)) || FAILED(family->GetFamilyNames(&names)) ||
			   FAILED(names->FindLocaleName(L"en-us", &index, &exists)) || FAILED(names->GetString(exists ? index : 0, name, 128)))
			{
				return found;
			}

			const bool cjk = !wcsncmp(name, L"Yu Gothic", 9) || !wcsncmp(name, L"Microsoft YaHei", 15) ||
			                 !wcsncmp(name, L"Microsoft JhengHei", 18) || !wcsncmp(name, L"Meiryo", 6);
			const size_t len = wcslen(name);
			if(!cjk || len <= 3 || wcscmp(name + len - 3, L" UI")) return found;

			name[len - 3] = 0;
			ComPtr<IDWriteFontFamily> plain_family;
			ComPtr<IDWriteFont> plain;
			if(FAILED(fonts->FindFamilyName(name, &index, &exists)) || !exists || FAILED(fonts->GetFontFamily(index, &plain_family)) ||
			   FAILED(plain_family->GetFirstMatchingFont(found->GetWeight(), found->GetStretch(), found->GetStyle(), &plain)))
			{
				return found;
			}
			return plain;
		}
	} // namespace

	// a text's characters and the face each is drawn with
	struct font::characters
	{
			const std::wstring& text;
			std::vector<uint32_t> codes;
			// of each character in the text
			std::vector<UINT32> places;
			std::vector<face*> faces;
			// gets the face of the one before it
			std::vector<char> joined;

			explicit characters(const std::wstring& t) : text(t)
			{
				for(size_t i = 0; i < t.size(); i++)
				{
					places.push_back(static_cast<UINT32>(i));
					uint32_t ch = t[i];
					if(IS_HIGH_SURROGATE(t[i]) && i + 1 < t.size() && IS_LOW_SURROGATE(t[i + 1]))
					{
						ch = 0x10000 + ((t[i] - 0xD800) << 10) + (t[i + 1] - 0xDC00);
						i++;
					}
					codes.push_back(ch);
				}

				faces.resize(codes.size(), nullptr);
				joined.resize(codes.size(), 0);
				m_glyphs.resize(codes.size());
				for(size_t i = 1; i < codes.size(); i++)
				{
					joined[i] = joins_previous(codes[i]) || codes[i - 1] == 0x200D;
				}
			}

			size_t count() const { return codes.size(); }

			// where the character starts, or the text's end
			UINT32 place(size_t i) const { return i < places.size() ? places[i] : static_cast<UINT32>(text.size()); }

			bool waits(size_t i) const { return !faces[i] && !joined[i]; }

			// some character (of the web font's range) has no face yet
			bool any_waits(const web_entry* range = nullptr) const
			{
				for(size_t i = 0; i < count(); i++)
				{
					if(waits(i) && (!range || range->covers(codes[i]))) return true;
				}
				return false;
			}

			// gives it to the characters it has
			void assign(face* fc, const web_entry* range = nullptr)
			{
				if(!fc || FAILED(fc->font_face->GetGlyphIndices(codes.data(), static_cast<UINT32>(count()), m_glyphs.data()))) return;

				for(size_t i = 0; i < count(); i++)
				{
					if(waits(i) && m_glyphs[i] && (!range || range->covers(codes[i]))) faces[i] = fc;
				}
			}

		private:
			std::vector<UINT16> m_glyphs;
	};

	void font::drop_provisional()
	{
		if(m_provisional_at == m_ctx.web_loads) return;

		m_provisional = false;
		m_shaped.clear();
		m_widths.clear();
	}

	const font::shaped& font::get_shaped(const std::string& text)
	{
		if(m_provisional) drop_provisional();

		auto it = m_shaped.find(text);
		if(it != m_shaped.end()) return it->second;
		if(m_shaped.size() >= 4096) m_shaped.clear();

		// the fonts and their caches outlive the documents that use them: an entry made in a document's heap (the host's thread
		// tag) would keep a page of that heap after the document is gone
		html::long_lived_scope long_lived;
		shaped& s = m_shaped[text];

		std::wstring wide = html::codec::utf8_to_wide(text);
		std::erase_if(wide, is_invisible);

		// a line or paragraph separator the primary font lacks is its space in Chrome, not a fallback font's glyph
		for(auto& ch : wide)
		{
			if((ch == 0x2028 || ch == 0x2029) && !primary_has(ch)) ch = L' ';
		}

		// emoji tags: the emoji font lacks subdivision flags
		for(size_t i = 0; i + 1 < wide.size();)
		{
			if(wide[i] == 0xDB40 && wide[i + 1] >= 0xDC20 && wide[i + 1] <= 0xDC7F)
				wide.erase(i, 2);
			else
				i++;
		}

		// a font shared with later pages must not keep the fallback's glyphs
		const uint64_t loads = m_ctx.web_loads;
		const deferral_scope scope;
		shape(wide, s);
		if(scope.deferred() && !m_provisional)
		{
			m_provisional = true;
			m_provisional_at = loads;
		}
		return s;
	}

	void font::shape(const std::wstring& text, shaped& out)
	{
		if(text.empty()) return;

		characters c(text);
		pick_special_faces(c);
		pick_listed_faces(c);
		pick_fallback_faces(c);

		for(size_t i = 0; i < c.count(); i++)
		{
			if(c.joined[i]) c.faces[i] = i > 0 ? c.faces[i - 1] : m_primary.get();
			if(!c.faces[i]) c.faces[i] = m_primary.get();
		}

		for(size_t i = 0; i < c.count();)
		{
			size_t j = i + 1;
			while(j < c.count() && c.faces[j] == c.faces[i])
			{
				j++;
			}
			if(c.faces[i]) shape_run(text.c_str() + c.place(i), c.place(j) - c.place(i), c.faces[i], out);
			i = j;
		}
	}

	void font::pick_special_faces(characters& c)
	{
		// emoji presentation sequences use the emoji font
		for(size_t i = 0; i + 1 < c.count(); i++)
		{
			const uint32_t next = c.codes[i + 1];
			const bool sequence = next == 0xFE0F || (next >= 0x1F3FB && next <= 0x1F3FF) || next == 0x200D;
			if(c.joined[i] || !sequence || c.codes[i] < 0x2000) continue;

			if(!m_emoji_tried)
			{
				m_emoji_tried = true;
				m_emoji = m_ctx.system_face(L"Segoe UI Emoji", m_weight, DWRITE_FONT_STYLE_NORMAL);
			}
			if(!m_emoji) break;
			if(has_glyph(*m_emoji, c.codes[i])) c.faces[i] = m_emoji.get();
		}

		// DEL: no font of the list counts as having it, the system fallback gives SimSun (invisible, half an em)
		for(size_t i = 0; i < c.count(); i++)
		{
			if(c.codes[i] != 0x7F || !c.waits(i)) continue;

			if(!m_del_tried)
			{
				m_del_tried = true;
				m_del = m_ctx.system_face(L"SimSun", DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL);
			}
			c.faces[i] = m_del.get();
		}
	}

	// the list's web and system fonts in list order, then the standard font
	void font::pick_listed_faces(characters& c)
	{
		size_t web = 0;
		size_t more = 0;
		bool primary_done = false;
		while(c.any_waits())
		{
			const int web_order = web < m_web.size() ? m_web[web].src.order : INT_MAX;
			const int more_order = more < m_more.size() ? m_more[more].order : INT_MAX;
			const int primary_order = primary_done ? INT_MAX : m_primary_order;
			if(web < m_web.size() && web_order <= primary_order && web_order <= more_order)
			{
				const size_t k = web++;
				if(c.any_waits(&m_web[k])) c.assign(web_face_at(k), &m_web[k]);
			}
			else if(!primary_done && primary_order <= more_order)
			{
				primary_done = true;
				for(size_t i = 0; i < c.count(); i++)
				{
					if(c.waits(i) && c.codes[i] <= 0x20) c.faces[i] = m_primary.get();
				}
				c.assign(m_primary.get());
			}
			else if(more < m_more.size())
			{
				system_entry& e = m_more[more++];
				if(!e.tried)
				{
					e.tried = true;
					e.fc = m_ctx.system_face(e.name, m_weight, m_style, m_stretch);
				}
				c.assign(e.fc.get());
			}
			else
			{
				break;
			}
		}
	}

	void font::pick_fallback_faces(characters& c)
	{
		for(size_t i = 0; i < c.count();)
		{
			if(!c.waits(i))
			{
				i++;
				continue;
			}

			size_t j = i;
			while(j < c.count() && !c.faces[j])
			{
				j++;
			}

			UINT32 end = c.place(j);
			face* used = script_face(c, i, j, end);
			if(!used) used = system_fallback_face(c, i, end);
			if(!used) used = m_primary.get();

			size_t k = i;
			for(; k < c.count() && c.place(k) < end; k++)
			{
				if(!c.faces[k]) c.faces[k] = used;
			}
			i = std::max(k, i + 1);
		}
	}

	// Chrome's own choice for some scripts, before the system fallback
	face* font::script_face(const characters& c, size_t i, size_t j, UINT32& end)
	{
		const wchar_t* family = chrome_script_font(c.codes[i]);
		const face_ptr fc = family ? m_ctx.system_face(family, m_weight, m_style, m_stretch) : nullptr;
		if(!fc) return nullptr;

		size_t k = i;
		while(k < j && chrome_script_font(c.codes[k]) == family && has_glyph(*fc, c.codes[k]))
		{
			k++;
		}
		if(k == i) return nullptr;

		// the context keeps the face
		end = c.place(k);
		return fc.get();
	}

	face* font::system_fallback_face(const characters& c, size_t i, UINT32& end)
	{
		IDWriteFontFallback* fallback = m_ctx.fallback();
		if(!fallback) return nullptr;

		const UINT32 pos = c.place(i);
		text_analysis a(c.text.c_str(), static_cast<UINT32>(c.text.size()));
		UINT32 mapped = 0;
		ComPtr<IDWriteFont> found;
		FLOAT scale = 1;
		const HRESULT hr = fallback->MapCharacters(&a, pos, end - pos, m_ctx.system_fonts(), m_family.c_str(), m_weight, m_style, m_stretch,
		                                           &mapped, &found, &scale);
		if(FAILED(hr) || mapped == 0) return nullptr;

		end = std::min(end, pos + mapped);
		return found ? m_ctx.font_face(without_ui(m_ctx.system_fonts(), found).Get()).get() : nullptr;
	}

	void font::shape_run(const wchar_t* text, UINT32 len, face* fc, shaped& out)
	{
		IDWriteTextAnalyzer1* analyzer = m_ctx.analyzer();
		if(!analyzer || !len) return;

		text_analysis a(text, len);
		const bool simple = std::all_of(text, text + len, [](wchar_t ch) { return ch < 0x0250; });
		DWRITE_SCRIPT_ANALYSIS latin;
		if(simple && latin_analysis(analyzer, latin))
		{
			a.scripts.push_back({0, len, latin});
		}
		else
		{
			analyzer->AnalyzeScript(&a, 0, len, &a);
			analyzer->AnalyzeBidi(&a, 0, len, &a);
		}
		std::sort(a.scripts.begin(), a.scripts.end(), [](const auto& x, const auto& y) { return x.pos < y.pos; });

		const UINT32 space_code = ' ';
		UINT16 space = 0;
		if(m_word_spacing != 0) fc->font_face->GetGlyphIndices(&space_code, 1, &space);

		for(const auto& seg : a.scripts)
		{
			for(UINT32 p = seg.pos; p < seg.pos + seg.len;)
			{
				const UINT8 level = a.levels[p];
				UINT32 q = p + 1;
				while(q < seg.pos + seg.len && a.levels[q] == level)
				{
					q++;
				}
				shape_piece(text + p, q - p, seg.sa, level, fc, space, out);
				p = q;
			}
		}
	}

	// text of one script and one direction; space is the glyph word spacing is added to (0: none)
	void font::shape_piece(const wchar_t* text, UINT32 len, const DWRITE_SCRIPT_ANALYSIS& script, UINT8 level, face* fc, UINT16 space,
	                       shaped& out)
	{
		IDWriteTextAnalyzer1* analyzer = m_ctx.analyzer();
		const BOOL rtl = (level & 1) != 0;
		const DWRITE_TYPOGRAPHIC_FEATURES typographic = {m_features.data(), static_cast<UINT32>(m_features.size())};
		const DWRITE_TYPOGRAPHIC_FEATURES* features = &typographic;
		const UINT32 ranges = m_features.empty() ? 0 : 1;
		const DWRITE_TYPOGRAPHIC_FEATURES** feature_list = ranges ? &features : nullptr;
		const UINT32* feature_range = ranges ? &len : nullptr;

		std::vector<UINT16> clusters(len);
		std::vector<DWRITE_SHAPING_TEXT_PROPERTIES> text_props(len);
		std::vector<UINT16> glyphs;
		std::vector<DWRITE_SHAPING_GLYPH_PROPERTIES> glyph_props;

		UINT32 count = 0;
		UINT32 room = len * 3 / 2 + 16;
		HRESULT hr;
		for(;;)
		{
			glyphs.resize(room);
			glyph_props.resize(room);
			hr = analyzer->GetGlyphs(text, len, fc->font_face.Get(), FALSE, rtl, &script, nullptr, nullptr, feature_list, feature_range,
			                         ranges, room, clusters.data(), text_props.data(), glyphs.data(), glyph_props.data(), &count);
			if(hr != HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) || room >= len * 8 + 64) break;
			room *= 2;
		}
		if(FAILED(hr)) return;

		run r;
		r.fc = fc;
		r.bidi_level = level;
		r.glyphs.assign(glyphs.begin(), glyphs.begin() + count);
		r.advances.resize(count);
		r.offsets.resize(count);
		hr = analyzer->GetGlyphPlacements(text, clusters.data(), text_props.data(), len, r.glyphs.data(), glyph_props.data(), count,
		                                  fc->font_face.Get(), m_size, FALSE, rtl, &script, nullptr, feature_list, feature_range, ranges,
		                                  r.advances.data(), r.offsets.data());
		if(FAILED(hr)) return;

		// letter-spacing after every glyph, the last one too
		for(UINT32 g = 0; g < count; g++)
		{
			r.advances[g] += static_cast<float>(m_letter_spacing);
			if(space && r.glyphs[g] == space) r.advances[g] += static_cast<float>(m_word_spacing);
			r.width += r.advances[g];
		}

		out.width += r.width;
		out.runs.push_back(std::move(r));
	}
} // namespace yurba::html::render
