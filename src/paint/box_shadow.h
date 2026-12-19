#pragma once
#include "../layers/clip_stack.h"

namespace yurba::html::render
{
	void paint_box_shadow(draw_context& ctx, const clip_stack& clips, const html::box_shadow& shadow, const html::position& box,
	                      const html::border_radiuses& radius);
} // namespace yurba::html::render
