#include <yurba/html/render/container.h>
#include <yurba/html/render/offscreen.h>

namespace yurba::html::render
{
	namespace
	{
		class offscreen_container : public container
		{
			public:
				using container::container;

				void make_url(const char* url, const char*, std::string& out) override { out = url ? url : ""; }

				void set_caption(const char*) override {}

				void set_base_url(const char*) override {}

				void import_css(std::string&, const std::string&, std::string&) override {}

				void on_anchor_click(const char*, const html::element::ptr&) override {}

				void set_cursor(const char*) override {}

				void load_image(const char*, const char*, bool) override {}

				void on_mouse_event(const html::element::ptr&, html::mouse_event) override {}

				void get_viewport(html::position& viewport) const override { viewport = html::position(0, 0, 800, 600); }
		};
	} // namespace

	std::shared_ptr<html::document_container> make_offscreen_container(std::shared_ptr<font_context> fonts)
	{
		return std::make_shared<offscreen_container>(std::move(fonts));
	}
} // namespace yurba::html::render
