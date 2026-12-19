#pragma once
#include <yurba/html/document_container.h>
#include <yurba/html/render/text.h>

namespace yurba::html::render
{
	// how a page wants an @font-face font
	struct web_face_request
	{
			html::font_face face;
			int weight = 400;
			int size = 0;
			bool synthetic_bold = false;
			bool synthetic_italic = false;
			// font-variation-settings: "wght=500,..."
			std::string variations;
	};

	// The first of the face's sources that loads. Downloads the file unless the thread defers it (defer_web_fonts).
	web_face load_web_face(const std::shared_ptr<font_context>& ctx, const web_face_request& request);

	// tells apart the fonts made from different rules
	std::string font_face_key(const html::font_face& face, bool bold, bool italic);

	// Notes whether this thread skipped a file (defer_web_fonts) while it lives; a skip counts for the scopes around it too.
	class deferral_scope
	{
		public:
			deferral_scope();
			~deferral_scope();
			deferral_scope(const deferral_scope&) = delete;
			deferral_scope& operator=(const deferral_scope&) = delete;

			bool deferred() const;

		private:
			bool m_before;
	};
} // namespace yurba::html::render
