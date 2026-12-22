#pragma once
#include "bitmap_pool.h"
#include "clip_stack.h"
#include <memory>

namespace yurba::html::render
{
	// Any thread. Lengths are CSS px in the space `world` maps to device px; its translation doesn't matter.
	std::shared_ptr<draw::image> filter_image(draw::context& dc, const std::shared_ptr<draw::image>& input, const html::css_filter& filter,
	                                          const draw::matrix& world);
	// lengths are CSS px times scale
	std::shared_ptr<draw::image> filter_image(draw::context& dc, const std::shared_ptr<draw::image>& input, const html::css_filter& filter,
	                                          double scale);

	// device px a filter can reach beyond what it filters
	float filter_margin(const html::css_filter& filter, const draw::matrix& world);

	// filters what's already painted under the layer's border box, honoring its radius
	void paint_backdrop_filter(draw_context& ctx, const clip_stack& clips, bitmap_pool& pool, const html::css_filter& filter,
	                           const html::background_layer& layer);
} // namespace yurba::html::render
