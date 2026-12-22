#include <yurba/display/draw.h>
#include <yurba/html/render/print.h>
#include <commdlg.h>
#include <winspool.h>
#include <algorithm>
#include <cmath>
#include <cwchar>

#pragma comment(lib, "winspool.lib")
#pragma comment(lib, "comdlg32.lib")

namespace yurba::html::render::print
{
	namespace
	{
		namespace draw = yurba::display::draw;

		// GPU bitmaps have a size limit
		constexpr float k_max_dpi = 200;

		// what EnumPrinters gives at a level; strings point into data
		struct printer_list
		{
				std::vector<BYTE> data;
				DWORD count = 0;
		};

		printer_list installed_printers(DWORD level)
		{
			const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
			DWORD needed = 0;
			printer_list ret;

			EnumPrintersW(flags, nullptr, level, nullptr, 0, &needed, &ret.count);
			ret.data.resize(needed);
			if(!needed || !EnumPrintersW(flags, nullptr, level, ret.data.data(), needed, &needed, &ret.count)) return {};
			return ret;
		}
	} // namespace

	bool start(HDC printer, const job& j, const std::wstring& title, const std::wstring& output, printer_doc& out)
	{
		out = printer_doc();
		if(!printer) return false;

		const int dpi_x = GetDeviceCaps(printer, LOGPIXELSX);
		const int dpi_y = GetDeviceCaps(printer, LOGPIXELSY);
		out.phys_w = GetDeviceCaps(printer, PHYSICALWIDTH);
		out.phys_h = GetDeviceCaps(printer, PHYSICALHEIGHT);
		out.off_x = GetDeviceCaps(printer, PHYSICALOFFSETX);
		out.off_y = GetDeviceCaps(printer, PHYSICALOFFSETY);

		DOCINFOW info = {sizeof(info)};
		info.lpszDocName = title.empty() ? L"Document" : title.c_str();
		info.lpszOutput = output.empty() ? nullptr : output.c_str();

		// StartDoc first: a driver asking for a file name runs the caller's tasks in its dialog loop
		if(dpi_x <= 0 || dpi_y <= 0 || out.phys_w <= 0 || out.phys_h <= 0 || StartDocW(printer, &info) <= 0)
		{
			DeleteDC(printer);
			return false;
		}

		out.dc = printer;
		out.j = j;
		out.j.paper_w = out.phys_w * 25.4f / dpi_x;
		out.j.paper_h = out.phys_h * 25.4f / dpi_y;

		const auto max_size = static_cast<float>(draw::device::get().max_bitmap_size());
		const float k = std::min(k_max_dpi, static_cast<float>(dpi_x)) / 25.4f;
		out.k = std::min(k, max_size / std::max(out.j.paper_w, out.j.paper_h));
		out.bw = static_cast<unsigned>(std::ceil(out.j.paper_w * out.k));
		out.bh = static_cast<unsigned>(std::ceil(out.j.paper_h * out.k));
		return true;
	}

	void put_sheet(printer_doc& d, const unsigned char* bgra)
	{
		if(!d.dc) return;

		BITMAPINFO info = {};
		info.bmiHeader.biSize = sizeof(info.bmiHeader);
		info.bmiHeader.biWidth = static_cast<LONG>(d.bw);
		info.bmiHeader.biHeight = -static_cast<LONG>(d.bh);
		info.bmiHeader.biPlanes = 1;
		info.bmiHeader.biBitCount = 32;
		info.bmiHeader.biCompression = BI_RGB;

		StartPage(d.dc);
		SetStretchBltMode(d.dc, HALFTONE);
		SetBrushOrgEx(d.dc, 0, 0, nullptr);
		// device coordinates start at the printable area
		StretchDIBits(d.dc, -d.off_x, -d.off_y, d.phys_w, d.phys_h, 0, 0, static_cast<int>(d.bw), static_cast<int>(d.bh), bgra, &info,
		              DIB_RGB_COLORS, SRCCOPY);
		EndPage(d.dc);
		d.printed++;
	}

	int finish(printer_doc& d)
	{
		if(!d.dc) return 0;

		EndDoc(d.dc);
		DeleteDC(d.dc);
		d.dc = nullptr;
		return d.printed;
	}

	int to_printer(HDC printer, html::document* doc, job j, const labels& text, const std::wstring& output)
	{
		if(!printer) return 0;
		if(!doc)
		{
			DeleteDC(printer);
			return 0;
		}

		printer_doc d;
		if(!start(printer, j, text.title, output, d)) return 0;

		const layout l = begin(doc, d.j);
		std::vector<unsigned char> pixels;
		for(size_t i = 0; i < l.tops.size(); i++)
		{
			if(!d.j.wanted(static_cast<int>(i) + 1)) continue;
			if(!draw_sheet(doc, l, i, d.k, d.bw, d.bh, text, pixels)) break;
			put_sheet(d, pixels.data());
		}
		return finish(d);
	}

	bool ask(HWND owner, job& j, HDC& printer)
	{
		printer = nullptr;

		PRINTPAGERANGE ranges[16] = {};
		PRINTDLGEXW dialog = {sizeof(dialog)};
		dialog.hwndOwner = owner;
		dialog.Flags = PD_RETURNDC | PD_USEDEVMODECOPIESANDCOLLATE | PD_NOSELECTION | PD_NOCURRENTPAGE;
		dialog.nMaxPageRanges = ARRAYSIZE(ranges);
		dialog.lpPageRanges = ranges;
		dialog.nMinPage = 1;
		dialog.nMaxPage = 9999;
		dialog.nCopies = 1;
		dialog.nStartPage = START_PAGE_GENERAL;

		const HRESULT hr = PrintDlgExW(&dialog);
		if(dialog.hDevMode) GlobalFree(dialog.hDevMode);
		if(dialog.hDevNames) GlobalFree(dialog.hDevNames);
		if(FAILED(hr) || dialog.dwResultAction != PD_RESULT_PRINT || !dialog.hDC)
		{
			if(dialog.hDC) DeleteDC(dialog.hDC);
			return false;
		}

		j.pages.clear();
		if(dialog.Flags & PD_PAGENUMS)
		{
			for(DWORD i = 0; i < dialog.nPageRanges; i++)
			{
				j.pages.emplace_back(static_cast<int>(ranges[i].nFromPage), static_cast<int>(ranges[i].nToPage));
			}
		}
		printer = dialog.hDC;
		return true;
	}

	std::vector<std::wstring> printers(std::wstring* default_name)
	{
		const printer_list list = installed_printers(4);
		const auto* info = reinterpret_cast<const PRINTER_INFO_4W*>(list.data.data());

		std::vector<std::wstring> out;
		for(DWORD i = 0; i < list.count; i++)
		{
			if(info[i].pPrinterName) out.push_back(info[i].pPrinterName);
		}

		if(default_name)
		{
			wchar_t name[512] = {};
			DWORD size = ARRAYSIZE(name);
			*default_name = GetDefaultPrinterW(name, &size) ? name : L"";
		}
		return out;
	}

	HDC open(const std::wstring& printer_name)
	{
		if(printer_name.empty()) return nullptr;
		return CreateDCW(L"WINSPOOL", printer_name.c_str(), nullptr, nullptr);
	}

	std::wstring pdf_printer()
	{
		const printer_list list = installed_printers(2);
		const auto* info = reinterpret_cast<const PRINTER_INFO_2W*>(list.data.data());

		// the name is localized; the driver isn't
		for(DWORD i = 0; i < list.count; i++)
		{
			const bool driver = info[i].pDriverName && !wcscmp(info[i].pDriverName, L"Microsoft Print To PDF");
			if(driver && info[i].pPrinterName) return info[i].pPrinterName;
		}
		for(DWORD i = 0; i < list.count; i++)
		{
			if(info[i].pPrinterName && wcsstr(info[i].pPrinterName, L"PDF")) return info[i].pPrinterName;
		}
		return {};
	}
} // namespace yurba::html::render::print
