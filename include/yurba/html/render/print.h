#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <yurba/display/draw.h>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace yurba::html
{
	class document;
	class document_container;
	class display_list;
} // namespace yurba::html

// Every call touches the document, so it runs on the thread that owns it.
namespace yurba::html::render::print
{
	// the sheet as held: landscape has paper_w as the wider side
	struct job
	{
			// mm
			float paper_w = 210;
			float paper_h = 297;
			// mm: left, top, right, bottom
			float margin[4] = {10, 10, 10, 10};
			// 0.1 .. 2
			float zoom = 1;
			bool backgrounds = false;
			bool headers = false;
			bool color = true;
			// 1-based inclusive; empty means all pages
			std::vector<std::pair<int, int>> pages;

			float content_w() const { return paper_w - margin[0] - margin[2]; }

			float content_h() const { return paper_h - margin[1] - margin[3]; }

			bool wanted(int page) const;
	};

	struct labels
	{
			std::wstring title;
			std::wstring url;
	};

	struct layout
	{
			job settings;
			// where each page starts, document CSS px
			std::vector<float> tops;
			float doc_height = 0;
			// one sheet's content area
			float css_w = 0;
			float css_h = 0;

			size_t pages() const { return tops.size(); }

			float top(size_t i) const { return i < tops.size() ? tops[i] : 0; }

			float bottom(size_t i) const { return i + 1 < tops.size() ? tops[i + 1] : doc_height; }
	};

	// the document stays in print media until end()
	layout begin(html::document* doc, const job& j);
	// the caller then lays the document out again for its window
	void end(html::document* doc);

	// Draws a list on white for draw_sheet (opaque BGRA, w * 4 bytes per row): a process whose drawing is done by another one
	// sets it. Without one the sheets are drawn here.
	using painter = std::function<bool(const html::display_list& list, html::document_container* container, float scale,
	                                   const yurba::display::draw::rect& clip, unsigned w, unsigned h, std::vector<unsigned char>& bgra)>;
	void set_painter(painter p);

	// k pixels per mm; bgra is opaque, bw * 4 bytes per row
	bool draw_sheet(html::document* doc, const layout& l, size_t index, float k, unsigned bw, unsigned bh, const labels& text,
	                std::vector<unsigned char>& bgra);

	// Takes over and deletes the DC; the paper size is the printer's. output names the PDF printer's file. Returns the sheets
	// printed; call end() after it.
	int to_printer(HDC printer, html::document* doc, job j, const labels& text, const std::wstring& output = {});

	// to_printer in two halves, for a document drawn somewhere else (another process): the printer's side opens the document
	// and says the sheet size, the document's side draws each wanted sheet (draw_sheet at k, bw, bh), the printer's side puts
	// them on paper.
	struct printer_doc
	{
			HDC dc = nullptr;
			// paper_w and paper_h are the printer's
			job j;
			// sheet pixels per mm
			float k = 0;
			// sheet bitmap size
			unsigned bw = 0;
			unsigned bh = 0;
			int phys_w = 0;
			int phys_h = 0;
			int off_x = 0;
			int off_y = 0;
			int printed = 0;
	};

	// Takes over the DC (deleted on failure and by finish); false if the printer refused the document.
	bool start(HDC printer, const job& j, const std::wstring& title, const std::wstring& output, printer_doc& out);
	// one sheet, bw x bh opaque BGRA
	void put_sheet(printer_doc& d, const unsigned char* bgra);
	// ends the document and deletes the DC; returns the sheets printed
	int finish(printer_doc& d);

	// the Windows print dialog; printer goes to to_printer
	bool ask(HWND owner, job& j, HDC& printer);

	std::vector<std::wstring> printers(std::wstring* default_name = nullptr);
	HDC open(const std::wstring& printer_name);
	// localized name of "Microsoft Print to PDF"; empty if not installed
	std::wstring pdf_printer();
} // namespace yurba::html::render::print
