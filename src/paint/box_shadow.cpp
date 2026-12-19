#include "box_shadow.h"
#include <algorithm>
#include <cmath>

namespace yurba::html::render
{
	using html::operator""_px;

	void paint_box_shadow(draw_context& ctx, const clip_stack& clips, const html::box_shadow& shadow, const html::position& box,
	                      const html::border_radiuses& radius)
	{
		if(box.width <= 0_px || box.height <= 0_px || shadow.color.alpha == 0) return;

		const float spread = static_cast<float>(shadow.spread);
		const float grow = shadow.inset ? -spread : spread;

		html::position shape;
		shape.x = box.x + shadow.x - html::pixel_t(grow);
		shape.y = box.y + shadow.y - html::pixel_t(grow);
		shape.width = std::max(0_px, box.width + html::pixel_t(grow * 2));
		shape.height = std::max(0_px, box.height + html::pixel_t(grow * 2));

		html::border_radiuses shape_radius = radius;
		for(html::pixel_t* r :
		    {&shape_radius.top_left_x, &shape_radius.top_left_y, &shape_radius.top_right_x, &shape_radius.top_right_y,
		     &shape_radius.bottom_left_x, &shape_radius.bottom_left_y, &shape_radius.bottom_right_x, &shape_radius.bottom_right_y})
		{
			if(*r > 0_px) *r = std::max(0_px, *r + html::pixel_t(grow));
		}

		draw::box_shadow s;
		s.shape = render::rounded_box(shape, shape_radius);
		s.box = render::rounded_box(box, radius);
		// sigma = blur / 2
		s.sigma = std::max(0.0f, static_cast<float>(shadow.blur)) / 2;
		s.c = render::color(shadow.color);
		s.inset = shadow.inset;

		const float margin = std::ceil(s.sigma * 3) + 2;
		const draw::rect reach = expanded(shadow.inset ? s.box.r : s.shape.r, margin);
		if(empty(intersect(ctx.world.bounds(reach), ctx.paint_clip))) return;

		clips.sync(ctx);
		ctx.dc().draw_box_shadow(s);
	}
} // namespace yurba::html::render
