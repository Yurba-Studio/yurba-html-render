#include <yurba/html/render/text.h>
#include <algorithm>
#include <cwctype>

namespace yurba::html::render
{
	namespace
	{
		face_ptr make_face(const ComPtr<IDWriteFontFace>& made)
		{
			auto ret = std::make_shared<face>();
			if(!made || FAILED(made.As(&ret->font_face))) return nullptr;

			ret->font_face->GetMetrics(&ret->metrics);
			ret->color = ret->font_face->IsColorFont() != FALSE;
			return ret;
		}

		std::wstring lower(std::wstring text)
		{
			std::transform(text.begin(), text.end(), text.begin(), ::towlower);
			return text;
		}

		// what a family name's suffix says; 0: nothing
		struct variant
		{
				std::wstring family;
				int weight = 0;
				int stretch = 0;
		};

		// As Blink (font_cache_skia_win.cc TypefacesHasWeightSuffix/TypefacesHasStretchSuffix): a family DirectWrite doesn't know
		// may be a GDI-style name with a weight or width suffix. DirectWrite files "Arial Black" under Arial at weight 900 and
		// "Arial Narrow" under Arial condensed, so those names mean that family with that weight or width; a weight suffix is
		// tried before a width one.
		std::optional<variant> variant_of(const std::wstring& family)
		{
			struct suffix
			{
					const wchar_t* text;
					int value;
			};

			static const suffix weights[] = {
				{L" thin", 100},      {L" extralight", 200}, {L" ultralight", 200}, {L" light", 300},
				{L" regular", 400},   {L" medium", 500},     {L" demibold", 600},   {L" semibold", 600},
				{L" extrabold", 800}, {L" ultrabold", 800},  {L" black", 900},      {L" heavy", 900},
			};
			static const suffix stretches[] = {
				{L" ultracondensed", DWRITE_FONT_STRETCH_ULTRA_CONDENSED},
				{L" extracondensed", DWRITE_FONT_STRETCH_EXTRA_CONDENSED},
				{L" condensed", DWRITE_FONT_STRETCH_CONDENSED},
				{L" narrow", DWRITE_FONT_STRETCH_CONDENSED},
				{L" semicondensed", DWRITE_FONT_STRETCH_SEMI_CONDENSED},
				{L" semiexpanded", DWRITE_FONT_STRETCH_SEMI_EXPANDED},
				{L" expanded", DWRITE_FONT_STRETCH_EXPANDED},
				{L" extraexpanded", DWRITE_FONT_STRETCH_EXTRA_EXPANDED},
				{L" ultraexpanded", DWRITE_FONT_STRETCH_ULTRA_EXPANDED},
			};

			// the family without the suffix, empty if it ends otherwise
			auto cut = [&](const suffix& s)
			{
				const size_t n = wcslen(s.text);
				const bool ends = family.size() > n && !_wcsicmp(family.c_str() + family.size() - n, s.text);
				return ends ? family.substr(0, family.size() - n) : std::wstring();
			};

			for(const suffix& s : weights)
			{
				std::wstring base = cut(s);
				if(!base.empty()) return variant{std::move(base), s.value, 0};
			}
			for(const suffix& s : stretches)
			{
				std::wstring base = cut(s);
				if(!base.empty()) return variant{std::move(base), 0, s.value};
			}
			return std::nullopt;
		}

		bool find_family(IDWriteFontCollection* fonts, const std::wstring& family, UINT32& index)
		{
			BOOL exists = FALSE;
			return fonts && SUCCEEDED(fonts->FindFamilyName(family.c_str(), &index, &exists)) && exists;
		}
	} // namespace

	font_context::font_context(file_loader loader) : m_loader(std::move(loader))
	{
		IDWriteFactory5* factory = draw::dwrite_factory();
		if(!factory) return;

		factory->GetSystemFontCollection(&m_system);

		// YURBA_HTML_EXTRA_FONTS=<file;file...> loads font files as if installed
		WCHAR extra[4096];
		const DWORD extra_len = GetEnvironmentVariableW(L"YURBA_HTML_EXTRA_FONTS", extra, ARRAYSIZE(extra));
		if(extra_len > 0 && extra_len < ARRAYSIZE(extra)) add_extra_fonts(*factory, std::wstring(extra, extra_len));

		factory->GetSystemFontFallback(&m_fallback);
		ComPtr<IDWriteTextAnalyzer> analyzer;
		if(SUCCEEDED(factory->CreateTextAnalyzer(&analyzer))) analyzer.As(&m_analyzer);

		m_memory_loader = new_memory_loader();
		if(FAILED(factory->RegisterFontFileLoader(m_memory_loader.Get()))) m_memory_loader.Reset();
	}

	font_context::~font_context()
	{
		// fonts first: their faces use the loader's files
		cache.clear();
		keys.clear();
		unused.clear();
		web_faces.clear();
		if(m_memory_loader) draw::dwrite_factory()->UnregisterFontFileLoader(m_memory_loader.Get());
	}

	void font_context::add_extra_fonts(IDWriteFactory5& factory, const std::wstring& files)
	{
		ComPtr<IDWriteFontSetBuilder1> builder;
		ComPtr<IDWriteFontSet> system_set;
		if(FAILED(factory.CreateFontSetBuilder(&builder)) || FAILED(factory.GetSystemFontSet(&system_set)) ||
		   FAILED(builder->AddFontSet(system_set.Get())))
		{
			return;
		}

		for(size_t start = 0; start < files.size();)
		{
			const size_t end = std::min(files.find(L';', start), files.size());
			const std::wstring path = files.substr(start, end - start);
			start = end + 1;

			ComPtr<IDWriteFontFile> file;
			if(!path.empty() && SUCCEEDED(factory.CreateFontFileReference(path.c_str(), nullptr, &file))) builder->AddFontFile(file.Get());
		}

		ComPtr<IDWriteFontSet> set;
		ComPtr<IDWriteFontCollection1> collection;
		if(SUCCEEDED(builder->CreateFontSet(&set)) && SUCCEEDED(factory.CreateFontCollectionFromFontSet(set.Get(), &collection)))
			collection.As(&m_system);
	}

	bool font_context::is_installed(const std::wstring& family)
	{
		const std::wstring key = lower(family);
		std::lock_guard<std::mutex> guard(m_faces_lock);
		auto it = m_installed.find(key);
		if(it != m_installed.end()) return it->second;

		UINT32 index = 0;
		bool installed = find_family(m_system.Get(), family, index);
		if(!installed)
		{
			const auto v = variant_of(family);
			installed = v && find_family(m_system.Get(), v->family, index);
		}
		m_installed[key] = installed;
		return installed;
	}

	face_ptr font_context::system_face(const std::wstring& family, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style,
	                                   DWRITE_FONT_STRETCH stretch)
	{
		std::wstring key = family + L"|" + std::to_wstring(weight) + L"|" + std::to_wstring(style);
		if(stretch != DWRITE_FONT_STRETCH_NORMAL) key += L"|" + std::to_wstring(stretch);
		key = lower(std::move(key));

		{
			std::lock_guard<std::mutex> guard(m_faces_lock);
			auto it = m_system_faces.find(key);
			if(it != m_system_faces.end()) return it->second;
		}

		UINT32 index = 0;
		bool exists = find_family(m_system.Get(), family, index);
		if(!exists)
		{
			const auto v = variant_of(family);
			exists = v && find_family(m_system.Get(), v->family, index);
			if(exists && v->weight) weight = static_cast<DWRITE_FONT_WEIGHT>(v->weight);
			if(exists && v->stretch) stretch = static_cast<DWRITE_FONT_STRETCH>(v->stretch);
		}

		face_ptr ret;
		ComPtr<IDWriteFontFamily> found;
		ComPtr<IDWriteFont> match;
		if(exists && SUCCEEDED(m_system->GetFontFamily(index, &found)) &&
		   SUCCEEDED(found->GetFirstMatchingFont(weight, stretch, style, &match)))
		{
			ret = font_face(match.Get());
		}

		std::lock_guard<std::mutex> guard(m_faces_lock);
		m_system_faces[key] = ret;
		return ret;
	}

	face_ptr font_context::font_face(IDWriteFont* system_font)
	{
		ComPtr<IDWriteFontFace> made;
		if(!system_font || FAILED(system_font->CreateFontFace(&made))) return nullptr;

		std::lock_guard<std::mutex> guard(m_faces_lock);
		auto it = m_font_faces.find(made.Get());
		if(it != m_font_faces.end()) return it->second;

		face_ptr ret = make_face(made);
		m_font_faces[made.Get()] = ret;
		return ret;
	}

	face_ptr font_context::memory_face(std::shared_ptr<const std::string> data, DWRITE_FONT_SIMULATIONS simulations)
	{
		IDWriteFactory5* factory = draw::dwrite_factory();
		if(!factory || !m_memory_loader || !data || data->empty()) return nullptr;

		const uint64_t key = memory_loader_add(m_memory_loader.Get(), data);
		ComPtr<IDWriteFontFile> file;
		if(FAILED(factory->CreateCustomFontFileReference(&key, sizeof(key), m_memory_loader.Get(), &file))) return nullptr;

		BOOL supported = FALSE;
		DWRITE_FONT_FILE_TYPE file_type;
		DWRITE_FONT_FACE_TYPE face_type;
		UINT32 faces = 0;
		if(FAILED(file->Analyze(&supported, &file_type, &face_type, &faces)) || !supported) return nullptr;

		IDWriteFontFile* files[] = {file.Get()};
		ComPtr<IDWriteFontFace> made;
		if(FAILED(factory->CreateFontFace(face_type, 1, files, 0, simulations, &made))) return nullptr;

		face_ptr ret = make_face(made);
		if(ret) ret->data = std::move(data);
		return ret;
	}

	void font_context::trim_web_instances()
	{
		auto is_instance = [](const auto& e)
		{
			return e.second.instance;
		};
		auto count = std::count_if(web_faces.begin(), web_faces.end(), is_instance);
		for(; count > static_cast<ptrdiff_t>(max_web_instances); count--)
		{
			auto oldest = web_faces.end();
			for(auto it = web_faces.begin(); it != web_faces.end(); ++it)
			{
				if(is_instance(*it) && (oldest == web_faces.end() || it->second.used < oldest->second.used)) oldest = it;
			}
			web_faces.erase(oldest);
		}
	}

	void font_context::forget_failed_web_fonts()
	{
		std::lock_guard<std::recursive_mutex> lock(web_lock);

		// pending entries must stay: their loading thread fills them
		std::erase_if(web_files, [](const auto& f) { return !f.second.loaded && !f.second.pending; });
		std::erase_if(web_faces, [](const auto& f) { return !f.second.wf.face; });
	}

	font* font_context::acquire(const std::string& key)
	{
		auto it = cache.find(key);
		if(it == cache.end()) return nullptr;

		cached_font& entry = it->second;
		if(entry.refs == 0) unused.erase(entry.unused);
		entry.refs++;
		return entry.font.get();
	}

	font* font_context::add(const std::string& key, const std::shared_ptr<font>& made)
	{
		if(font* cached = acquire(key)) return cached;

		cached_font entry;
		entry.font = made;
		entry.refs = 1;
		cache.emplace(key, std::move(entry));
		keys.emplace(made.get(), key);
		return made.get();
	}

	void font_context::release(const font* used)
	{
		auto key = keys.find(used);
		if(key == keys.end()) return;

		auto it = cache.find(key->second);
		if(it == cache.end() || it->second.refs <= 0 || --it->second.refs > 0) return;

		unused.push_back(key->second);
		it->second.unused = std::prev(unused.end());
		while(unused.size() > max_unused_fonts)
		{
			const std::string oldest = unused.front();
			unused.pop_front();
			auto old = cache.find(oldest);
			if(old == cache.end()) continue;

			keys.erase(old->second.font.get());
			cache.erase(old);
		}
	}

	std::string font_context::memory_report()
	{
		size_t fonts = 0;
		size_t unused_count = 0;
		size_t entries = 0;
		size_t bytes = 0;
		{
			std::lock_guard<std::mutex> lock(cache_lock);
			fonts = cache.size();
			unused_count = unused.size();
			for(auto& c : cache)
			{
				size_t font_entries = 0;
				size_t font_bytes = 0;
				c.second.font->cache_stats(font_entries, font_bytes);
				entries += font_entries;
				bytes += font_bytes;
			}
		}

		size_t files = 0;
		size_t file_bytes = 0;
		size_t faces = 0;
		{
			std::lock_guard<std::recursive_mutex> lock(web_lock);
			files = web_files.size();
			faces = web_faces.size();
			for(const auto& f : web_files)
			{
				file_bytes += f.second.sfnt ? f.second.sfnt->capacity() : 0;
			}
		}

		char buf[256];
		snprintf(buf, sizeof buf, "fonts %zu (%zu unused), shaping caches %zu entries %.1f MB; web font files %zu %.1f MB, faces %zu",
		         fonts, unused_count, entries, bytes / 1048576.0, files, file_bytes / 1048576.0, faces);
		return buf;
	}
} // namespace yurba::html::render
