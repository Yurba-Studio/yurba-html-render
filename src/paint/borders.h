#pragma once
#include "../layers/clip_stack.h"

namespace yurba::html::render
{
	void paint_borders(draw_context& ctx, const clip_stack& clips, const html::borders& borders, const html::position& pos);
}
