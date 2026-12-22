#include "filters.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace yurba::html::render
{
	namespace
	{
		using filter_function = html::css_filter_function;

		// 3x4 matrix on unpremultiplied 0..255 colors
		void color_function_matrix(const filter_function& fn, float m[3][4])
		{
			const float k = fn.amount;
			const float inv = 1 - k;

			auto set = [&](std::initializer_list<float> v)
			{
				auto it = v.begin();
				for(int i = 0; i < 3; i++)
				{
					for(int j = 0; j < 3; j++)
					{
						m[i][j] = *it++;
					}
					m[i][3] = 0;
				}
			};
			auto offset = [&](float v)
			{
				for(int i = 0; i < 3; i++)
				{
					m[i][3] = v;
				}
			};

			switch(fn.kind)
			{
			case filter_function::k_brightness:
				set({k, 0, 0, 0, k, 0, 0, 0, k});
				break;
			case filter_function::k_contrast:
				set({k, 0, 0, 0, k, 0, 0, 0, k});
				offset(127.5f * (1 - k));
				break;
			case filter_function::k_invert:
				set({1 - 2 * k, 0, 0, 0, 1 - 2 * k, 0, 0, 0, 1 - 2 * k});
				offset(255 * k);
				break;
			case filter_function::k_grayscale:
				set({0.2126f + 0.7874f * inv, 0.7152f - 0.7152f * inv, 0.0722f - 0.0722f * inv, 0.2126f - 0.2126f * inv,
				     0.7152f + 0.2848f * inv, 0.0722f - 0.0722f * inv, 0.2126f - 0.2126f * inv, 0.7152f - 0.7152f * inv,
				     0.0722f + 0.9278f * inv});
				break;
			case filter_function::k_sepia:
				set({0.393f + 0.607f * inv, 0.769f - 0.769f * inv, 0.189f - 0.189f * inv, 0.349f - 0.349f * inv, 0.686f + 0.314f * inv,
				     0.168f - 0.168f * inv, 0.272f - 0.272f * inv, 0.534f - 0.534f * inv, 0.131f + 0.869f * inv});
				break;
			case filter_function::k_saturate:
				set({0.213f + 0.787f * k, 0.715f - 0.715f * k, 0.072f - 0.072f * k, 0.213f - 0.213f * k, 0.715f + 0.285f * k,
				     0.072f - 0.072f * k, 0.213f - 0.213f * k, 0.715f - 0.715f * k, 0.072f + 0.928f * k});
				break;
			case filter_function::k_hue_rotate:
			{
				const float a = fn.amount * 3.14159265f / 180;
				const float c = std::cos(a);
				const float s = std::sin(a);
				set({0.213f + c * 0.787f - s * 0.213f, 0.715f - c * 0.715f - s * 0.715f, 0.072f - c * 0.072f + s * 0.928f,
				     0.213f - c * 0.213f + s * 0.143f, 0.715f + c * 0.285f + s * 0.140f, 0.072f - c * 0.072f - s * 0.283f,
				     0.213f - c * 0.213f - s * 0.787f, 0.715f - c * 0.715f + s * 0.715f, 0.072f + c * 0.928f + s * 0.072f});
			}
			break;
			default:
				set({1, 0, 0, 0, 1, 0, 0, 0, 1});
				break;
			}
		}

		draw::effect_ptr color_effect(draw::context& dc, draw::image* input, const filter_function& fn)
		{
			draw::effect_ptr e = dc.create_effect(draw::effect::kind::color_matrix);
			if(!e) return nullptr;

			float m[3][4];
			color_function_matrix(fn, m);

			// rows: input channels plus offset; columns: outputs
			float cm[20] = {};
			for(int o = 0; o < 3; o++)
			{
				for(int i = 0; i < 3; i++)
				{
					cm[i * 4 + o] = m[o][i];
				}
				cm[4 * 4 + o] = m[o][3] / 255.0f;
			}
			cm[3 * 4 + 3] = 1;

			e->set_input(0, input);
			e->set_color_matrix(cm, true);
			return e;
		}

		// what a circle's radius is multiplied by; a blur has one for both directions
		float mean_scale(const draw::matrix& m)
		{
			return std::sqrt(std::fabs(m.m11 * m.m22 - m.m12 * m.m21));
		}

		draw::effect_ptr drop_shadow_effect(draw::context& dc, draw::image* input, const filter_function& fn, const draw::matrix& world)
		{
			draw::effect_ptr shadow = dc.create_effect(draw::effect::kind::shadow);
			draw::effect_ptr move = dc.create_effect(draw::effect::kind::affine);
			draw::effect_ptr over = dc.create_effect(draw::effect::kind::composite);
			if(!shadow || !move || !over) return nullptr;

			shadow->set_input(0, input);
			shadow->set_blur(static_cast<float>(fn.blur.val() / 2 * mean_scale(world)));
			shadow->set_shadow_color(render::color(fn.color));

			move->set_input(0, shadow.get());
			const float x = static_cast<float>(fn.x.val());
			const float y = static_cast<float>(fn.y.val());
			move->set_affine(draw::matrix::translation(x * world.m11 + y * world.m21, x * world.m12 + y * world.m22),
			                 draw::interpolation::linear);

			over->set_input(0, move.get());
			over->set_input(1, input);
			return over;
		}

		// null: the function changes nothing, or the effect can't be made
		draw::effect_ptr function_effect(draw::context& dc, draw::image* input, const filter_function& fn, const draw::matrix& world)
		{
			switch(fn.kind)
			{
			case filter_function::k_blur:
			{
				if(fn.blur.val() <= 0) return nullptr;

				draw::effect_ptr e = dc.create_effect(draw::effect::kind::gaussian_blur);
				if(!e) return nullptr;

				e->set_input(0, input);
				e->set_blur(static_cast<float>(fn.blur.val() * mean_scale(world)));
				e->set_hard_border(false);
				return e;
			}
			case filter_function::k_opacity:
			{
				draw::effect_ptr e = dc.create_effect(draw::effect::kind::opacity);
				if(!e) return nullptr;

				e->set_input(0, input);
				e->set_opacity(std::clamp(fn.amount, 0.0f, 1.0f));
				return e;
			}
			case filter_function::k_drop_shadow:
				return drop_shadow_effect(dc, input, fn, world);
			default:
				return color_effect(dc, input, fn);
			}
		}

		float filter_reach(const html::css_filter& filter)
		{
			html::pixel_t l;
			html::pixel_t t;
			html::pixel_t r;
			html::pixel_t b;
			html::filter_extent(filter, l, t, r, b);

			return std::max({(float) l, (float) t, (float) r, (float) b});
		}
	} // namespace

	std::shared_ptr<draw::image> filter_image(draw::context& dc, const std::shared_ptr<draw::image>& input, const html::css_filter& filter,
	                                          const draw::matrix& world)
	{
		std::shared_ptr<draw::image> ret = input;
		for(const auto& fn : filter)
		{
			if(draw::effect_ptr e = function_effect(dc, ret.get(), fn, world)) ret = e;
		}
		return ret;
	}

	std::shared_ptr<draw::image> filter_image(draw::context& dc, const std::shared_ptr<draw::image>& input, const html::css_filter& filter,
	                                          double scale)
	{
		return filter_image(dc, input, filter, draw::matrix::scale(static_cast<float>(scale), static_cast<float>(scale)));
	}

	float filter_margin(const html::css_filter& filter, const draw::matrix& world)
	{
		const float across = std::fabs(world.m11) + std::fabs(world.m21);
		const float down = std::fabs(world.m12) + std::fabs(world.m22);
		return filter_reach(filter) * std::max(across, down) + 2;
	}

	void paint_backdrop_filter(draw_context& ctx, const clip_stack& clips, bitmap_pool& pool, const html::css_filter& filter,
	                           const html::background_layer& layer)
	{
		if(filter.empty()) return;

		if(ctx.backdrops)
		{
			ctx.backdrops->push_back({filter, layer.border_box, layer.border_radius, ctx.world, ctx.scale()});
			return;
		}

		draw::context& dc = ctx.dc();
		const auto& cur = ctx.current();
		const float margin = std::ceil(filter_reach(filter) * static_cast<float>(ctx.scale()));
		const draw::rect box = ctx.world.bounds(render::rect(layer.border_box));

		const int x1 = std::max(0, static_cast<int>(std::floor(box.left - margin - cur.x)));
		const int y1 = std::max(0, static_cast<int>(std::floor(box.top - margin - cur.y)));
		const int x2 = std::min(static_cast<int>(cur.bitmap->width()), static_cast<int>(std::ceil(box.right + margin - cur.x)));
		const int y2 = std::min(static_cast<int>(cur.bitmap->height()), static_cast<int>(std::ceil(box.bottom + margin - cur.y)));
		if(x2 <= x1 || y2 <= y1) return;

		draw::bitmap_ptr copy = pool.take(ctx, x2 - x1, y2 - y1, cur.bitmap->alpha_mode());
		if(!copy) return;

		// what is drawn in a rounded clip reaches the bitmap when its layer is popped
		ctx.pop_clips(0);

		const draw::point origin = {0, 0};
		const draw::rect from = {(float) x1, (float) y1, (float) x2, (float) y2};
		copy->copy_from(&origin, *cur.bitmap, &from);

		// the pool bitmap can be larger than the copy
		const draw::rect used = {0, 0, static_cast<float>(x2 - x1), static_cast<float>(y2 - y1)};
		std::shared_ptr<draw::image> input = copy;
		if(draw::effect_ptr crop = dc.create_effect(draw::effect::kind::crop))
		{
			crop->set_input(0, copy.get());
			crop->set_crop(used);
			input = crop;
		}
		std::shared_ptr<draw::image> result = filter_image(dc, input, filter, ctx.scale());

		clips.sync(ctx);

		const draw::path shape = render::rounded_rect(layer.border_box, layer.border_radius);
		draw::layer clip;
		clip.mask = &shape;
		dc.set_transform(ctx.target_matrix(ctx.world));
		dc.push_layer(clip);

		const draw::point at = {static_cast<float>(x1), static_cast<float>(y1)};
		dc.set_transform({});
		dc.draw_image(*result, &at, &used, draw::interpolation::nearest, draw::composite::bounded_source_copy);
		dc.pop_layer();

		ctx.apply_world();
		pool.give_back(ctx, copy);
	}
} // namespace yurba::html::render
