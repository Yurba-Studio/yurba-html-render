#pragma once
#include "../layers/clip_stack.h"

namespace yurba::html::render
{
	void paint_solid_fill(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer, const html::web_color& color);
	void paint_rect(draw_context& ctx, const clip_stack& clips, const html::position& pos, const html::web_color& color);

	void paint_linear_gradient(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer,
	                           const html::background_layer::linear_gradient& gradient);
	void paint_radial_gradient(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer,
	                           const html::background_layer::radial_gradient& gradient);
	void paint_conic_gradient(draw_context& ctx, const clip_stack& clips, const html::background_layer& layer,
	                          const html::background_layer::conic_gradient& gradient);

	// a marker that has no image
	void paint_list_marker(draw_context& ctx, const clip_stack& clips, const html::list_marker& marker);
} // namespace yurba::html::render
