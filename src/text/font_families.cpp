#include "font_families.h"
#include <yurba/html/codec.h>
#include <algorithm>
#include <climits>
#include <cwctype>

namespace yurba::html::render
{
	namespace
	{
		struct family_alias
		{
				enum use_t
				{
					// resolves in place
					generic,
					// in place when it is installed, as in Chrome
					alternate,
					// for a font missing on Windows: only if no installed font follows
					missing
				};

				const wchar_t* name;
				const wchar_t* family;
				use_t use;
		};

		const family_alias* alias_of(const std::wstring& name)
		{
			static const family_alias aliases[] = {
				{L"serif", L"Times New Roman", family_alias::generic},
				{L"sans-serif", L"Arial", family_alias::generic},
				{L"monospace", L"Consolas", family_alias::generic},
				{L"cursive", L"Comic Sans MS", family_alias::generic},
				{L"fantasy", L"Impact", family_alias::generic},
				{L"system-ui", L"Segoe UI", family_alias::generic},
				{L"ui-sans-serif", L"Segoe UI", family_alias::generic},
				{L"ui-serif", L"Georgia", family_alias::generic},
				{L"ui-monospace", L"Consolas", family_alias::generic},
				{L"ui-rounded", L"Segoe UI", family_alias::generic},
				{L"emoji", L"Segoe UI Emoji", family_alias::generic},
				{L"math", L"Cambria Math", family_alias::generic},
				{L"helvetica", L"Arial", family_alias::alternate},
				{L"times", L"Times New Roman", family_alias::alternate},
				{L"courier", L"Courier New", family_alias::alternate},
				{L"-apple-system", L"Segoe UI", family_alias::missing},
				{L"blinkmacsystemfont", L"Segoe UI", family_alias::missing},
				{L"helvetica neue", L"Arial", family_alias::missing},
				{L"sf pro text", L"Segoe UI", family_alias::missing},
				{L"sf pro display", L"Segoe UI", family_alias::missing},
				{L"roboto", L"Segoe UI", family_alias::missing},
				{L"ubuntu", L"Segoe UI", family_alias::missing},
				{L"cantarell", L"Segoe UI", family_alias::missing},
				{L"noto sans", L"Segoe UI", family_alias::missing},
				{L"liberation sans", L"Arial", family_alias::missing},
				{L"liberation serif", L"Times New Roman", family_alias::missing},
				{L"liberation mono", L"Courier New", family_alias::missing},
				{L"dejavu sans", L"Verdana", family_alias::missing},
				{L"dejavu sans mono", L"Consolas", family_alias::missing},
				{L"menlo", L"Consolas", family_alias::missing},
				{L"monaco", L"Consolas", family_alias::missing},
				{L"sf mono", L"Consolas", family_alias::missing},
			};

			auto it = std::find_if(std::begin(aliases), std::end(aliases), [&](const family_alias& a) { return name == a.name; });
			return it != std::end(aliases) ? it : nullptr;
		}

		enum generic_font
		{
			standard_font,
			serif_font,
			sans_serif_font,
			monospace_font,
			no_generic_font
		};

		// Chrome's settings for a script; null: none
		const wchar_t* script_font(int script, generic_font generic)
		{
			static const wchar_t* fonts[][4] = {
				{nullptr, nullptr, nullptr, nullptr},
				// Arabic
				{L"Times New Roman", L"Times New Roman", L"Segoe UI", L"Courier New"},
				// Hebrew
				{nullptr, nullptr, nullptr, nullptr},
				// Japanese
				{L"Meiryo", L"Yu Mincho", L"Meiryo", L"MS Gothic"},
				// Simplified Chinese
				{L"Microsoft YaHei", L"SimSun", L"Microsoft YaHei", L"NSimSun"},
				// Traditional Chinese
				{L"Microsoft JhengHei", L"PMingLiU", L"Microsoft JhengHei", L"MingLiU"},
				// Korean
				{L"Malgun Gothic", L"Batang", L"Malgun Gothic", L"GulimChe"},
			};

			if(script <= 0 || script >= static_cast<int>(std::size(fonts)) || generic == no_generic_font) return nullptr;
			return fonts[script][generic];
		}

		generic_font generic_of(const std::wstring& lower_name)
		{
			if(lower_name == L"serif") return serif_font;
			if(lower_name == L"sans-serif") return sans_serif_font;
			if(lower_name == L"monospace") return monospace_font;
			return no_generic_font;
		}

		// how far a face's weights are from the wanted one, in the order css-fonts-4 tries them
		int weight_distance(const html::font_face& f, int weight)
		{
			if(weight >= f.weight_min && weight <= f.weight_max) return 0;

			const int w = weight < f.weight_min ? f.weight_min : f.weight_max;
			if(weight >= 400 && weight <= 500)
			{
				if(w > weight && w <= 500) return w - weight;
				if(w < weight) return 1000 + weight - w;
				return 2000 + w - weight;
			}
			if(weight < 400) return w < weight ? weight - w : 1000 + w - weight;
			return w > weight ? w - weight : 1000 + weight - w;
		}
	} // namespace

	std::vector<font_family_entry> resolve_font_families(font_context& ctx, const std::string& family_list, const std::wstring& fallback,
	                                                     int script, const std::function<bool(const std::string&, int)>& web_family)
	{
		std::vector<font_family_entry> ret;
		auto add = [&](int order, const std::wstring& name)
		{
			const bool there = std::any_of(ret.begin(), ret.end(), [&](const auto& e) { return !_wcsicmp(e.name.c_str(), name.c_str()); });
			if(!there) ret.push_back({order, name});
		};
		auto installed_script_font = [&](generic_font generic)
		{
			const wchar_t* f = script_font(script, generic);
			return f && ctx.is_installed(f) ? f : nullptr;
		};

		const family_alias* missing = nullptr;
		int missing_order = 0;

		html::string_vector names;
		html::split_string(family_list, names, ",", "", "\"'");
		int order = -1;
		for(auto& entry : names)
		{
			html::trim(entry, " \t\"'");
			if(entry.empty()) continue;

			order++;
			if(web_family(entry, order)) continue;

			const std::wstring name = html::codec::utf8_to_wide(entry);
			std::wstring lower_name = name;
			std::transform(lower_name.begin(), lower_name.end(), lower_name.begin(), ::towlower);

			generic_font generic = generic_of(lower_name);
			if(generic == no_generic_font && name == fallback) generic = standard_font;
			if(const wchar_t* f = installed_script_font(generic))
			{
				add(order, f);
				continue;
			}

			if(ctx.is_installed(name))
			{
				add(order, name);
				continue;
			}

			const family_alias* alias = alias_of(lower_name);
			if(!alias) continue;

			const bool in_place =
				alias->use == family_alias::generic || (alias->use == family_alias::alternate && ctx.is_installed(alias->family));
			if(in_place)
			{
				add(order, alias->family);
			}
			else if(!missing && ret.empty())
			{
				missing = alias;
				missing_order = order;
			}
		}

		if(ret.empty())
		{
			if(missing)
				ret.push_back({missing_order, missing->family});
			else
				ret.push_back({INT_MAX - 1, fallback});
		}

		const wchar_t* standard = installed_script_font(standard_font);
		add(INT_MAX, standard ? std::wstring(standard) : fallback);
		return ret;
	}

	std::vector<const html::font_face*> match_font_faces(const html::font_face::vector& faces, const std::string& family, int weight,
	                                                     html::font_style style)
	{
		std::vector<const html::font_face*> ret;
		for(auto it = faces.rbegin(); it != faces.rend(); ++it)
		{
			if(!html::t_strcasecmp(it->family.c_str(), family.c_str())) ret.push_back(&*it);
		}
		if(ret.empty()) return ret;

		html::font_style want = style;
		if(std::none_of(ret.begin(), ret.end(), [&](const auto* f) { return f->style == style; }))
			want = style == html::font_style_italic ? html::font_style_normal : html::font_style_italic;

		std::erase_if(ret, [&](const auto* f) { return f->style != want; });

		int best = INT_MAX;
		for(const auto* f : ret)
		{
			best = std::min(best, weight_distance(*f, weight));
		}
		std::erase_if(ret, [&](const auto* f) { return weight_distance(*f, weight) != best; });
		return ret;
	}
} // namespace yurba::html::render
