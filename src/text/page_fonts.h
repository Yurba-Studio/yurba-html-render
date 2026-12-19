#pragma once
#include <yurba/html/render/container.h>
#include <memory>
#include <string>
#include <vector>

namespace yurba::html::render
{
	// Makes a container's fonts, from the families its document asks for and the document's @font-face rules.
	class page_fonts
	{
		public:
			page_fonts(container& owner, std::shared_ptr<font_context> fonts) : m_owner(owner), m_fonts(std::move(fonts)) {}

			// device_scale: the font's metrics round in device px
			html::uint_ptr create(const html::font_description& descr, const html::document* doc, double device_scale,
			                      html::font_metrics* fm);
			void destroy(html::uint_ptr handle);

			// see html::document_container
			int web_font_state(const std::string& url);
			void web_font_data(const std::string& url, const std::string& data);
			bool installed(const std::string& family);

		private:
			// the @font-face fonts a description asks for, and what tells them apart
			struct web_sources
			{
					std::vector<font_source> fonts;
					std::string key;
			};

			container& m_owner;
			std::shared_ptr<font_context> m_fonts;

			// false if no rule serves the family
			bool add_web_sources(const html::font_description& descr, const html::document& doc, const std::string& family, int order,
			                     web_sources& out);
			font* get_font(const html::font_description& descr, const web_sources& web, const std::vector<font_family_entry>& families,
			               double device_scale);
	};
} // namespace yurba::html::render
