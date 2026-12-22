#include "system_settings.h"
#include <yurba/html/codec.h>
#include <windows.h>
#include <cstdio>

namespace yurba::html::render
{
	namespace
	{
		bool read_dword_setting(HKEY root, const wchar_t* path, const wchar_t* name, DWORD& value)
		{
			HKEY key;
			if(RegOpenKeyExW(root, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return false;

			DWORD type = 0;
			DWORD size = sizeof(value);
			const LSTATUS status = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size);
			RegCloseKey(key);
			return status == ERROR_SUCCESS && type == REG_DWORD;
		}

		std::wstring mapped(const std::wstring& text, DWORD flags)
		{
			// not the user's locale: a Turkish Windows would turn i into a dotted I on every page
			const wchar_t* locale = LOCALE_NAME_INVARIANT;
			flags |= LCMAP_LINGUISTIC_CASING;

			const int size = static_cast<int>(text.size());
			const int len = LCMapStringEx(locale, flags, text.c_str(), size, nullptr, 0, nullptr, nullptr, 0);
			if(len <= 0) return text;

			std::wstring out(len, L'\0');
			LCMapStringEx(locale, flags, text.c_str(), size, out.data(), len, nullptr, nullptr, 0);
			return out;
		}

		std::wstring upper(const std::wstring& text)
		{
			std::wstring out = mapped(text, LCMAP_UPPERCASE);
			// Windows maps one character to one
			for(size_t at = out.find(L'\u00DF'); at != std::wstring::npos; at = out.find(L'\u00DF', at + 2))
			{
				out.replace(at, 1, L"SS");
			}
			return out;
		}
	} // namespace

	std::string system_color(const std::string& name)
	{
		static const struct
		{
				const char* name;
				int index;
		} colors[] = {
			{"ActiveBorder", COLOR_ACTIVEBORDER},
			{"ActiveCaption", COLOR_ACTIVECAPTION},
			{"AppWorkspace", COLOR_APPWORKSPACE},
			{"Background", COLOR_BACKGROUND},
			{"ButtonFace", COLOR_BTNFACE},
			{"ButtonHighlight", COLOR_BTNHIGHLIGHT},
			{"ButtonShadow", COLOR_BTNSHADOW},
			{"ButtonText", COLOR_BTNTEXT},
			{"CaptionText", COLOR_CAPTIONTEXT},
			{"GrayText", COLOR_GRAYTEXT},
			{"Highlight", COLOR_HIGHLIGHT},
			{"HighlightText", COLOR_HIGHLIGHTTEXT},
			{"InactiveBorder", COLOR_INACTIVEBORDER},
			{"InactiveCaption", COLOR_INACTIVECAPTION},
			{"InactiveCaptionText", COLOR_INACTIVECAPTIONTEXT},
			{"InfoBackground", COLOR_INFOBK},
			{"InfoText", COLOR_INFOTEXT},
			{"Menu", COLOR_MENU},
			{"MenuText", COLOR_MENUTEXT},
			{"Scrollbar", COLOR_SCROLLBAR},
			{"ThreeDDarkShadow", COLOR_3DDKSHADOW},
			{"ThreeDFace", COLOR_3DFACE},
			{"ThreeDHighlight", COLOR_3DHILIGHT},
			{"ThreeDLightShadow", COLOR_3DLIGHT},
			{"ThreeDShadow", COLOR_3DSHADOW},
			{"Window", COLOR_WINDOW},
			{"WindowFrame", COLOR_WINDOWFRAME},
			{"WindowText", COLOR_WINDOWTEXT},
		};

		for(const auto& c : colors)
		{
			if(html::t_strcasecmp(c.name, name.c_str())) continue;

			const DWORD rgb = GetSysColor(c.index);
			char text[8];
			snprintf(text, sizeof text, "#%02X%02X%02X", GetRValue(rgb), GetGValue(rgb), GetBValue(rgb));
			return text;
		}
		return {};
	}

	void read_system_media(html::media_features& media)
	{
		DWORD light_theme = 1;
		if(read_dword_setting(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
		                      light_theme))
		{
			media.dark_color_scheme = light_theme == 0;
		}

		BOOL animations = TRUE;
		if(SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0)) media.reduced_motion = !animations;

		HIGHCONTRASTW contrast = {sizeof(contrast)};
		if(SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0))
			media.forced_colors = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
	}

	std::string transformed_text(const std::string& text, html::text_transform transform)
	{
		const std::wstring wide = html::codec::utf8_to_wide(text);
		if(wide.empty()) return text;

		switch(transform)
		{
		case html::text_transform_uppercase:
			return html::codec::wide_to_utf8(upper(wide));
		case html::text_transform_lowercase:
			return html::codec::wide_to_utf8(mapped(wide, LCMAP_LOWERCASE));
		case html::text_transform_capitalize:
			return html::codec::wide_to_utf8(mapped(wide.substr(0, 1), LCMAP_UPPERCASE) + wide.substr(1));
		default:
			return text;
		}
	}
} // namespace yurba::html::render
