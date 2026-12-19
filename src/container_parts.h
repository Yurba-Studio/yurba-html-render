#pragma once
#include "canvas/canvas_set.h"
#include "layers/bitmap_pool.h"
#include "layers/cached_layers.h"
#include "layers/clip_stack.h"
#include "layers/filter_cache.h"
#include "layers/layer_stack.h"
#include "paint/images.h"
#include "text/page_fonts.h"
#include <yurba/html/render/container.h>

namespace yurba::html::render
{
	struct container::parts
	{
			page_fonts fonts;
			clip_stack clips;
			bitmap_pool pool;
			filter_cache filters;
			layer_stack layers;
			cached_layers kept_layers;
			image_painter images;
			canvas_set canvases;

			explicit parts(container& owner)
				: fonts(owner, owner.m_fonts),
				  layers(clips, pool, filters),
				  kept_layers(clips, owner.m_layer_stats),
				  images(clips),
				  canvases(owner)
			{
			}
	};
} // namespace yurba::html::render
