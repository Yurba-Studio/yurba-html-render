#pragma once
#include <yurba/html/document_container.h>
#include <memory>

namespace yurba::html::render
{
	class font_context;

	// A worker's document container: real canvases (OffscreenCanvas), nothing else drawn.
	std::shared_ptr<html::document_container> make_offscreen_container(std::shared_ptr<font_context> fonts);
} // namespace yurba::html::render
