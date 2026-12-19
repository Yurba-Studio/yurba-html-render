#pragma once
#include "../layers/clip_stack.h"
#include <yurba/html/svg_picture.h>
#include <yurba/html/render/image.h>
#include <list>

namespace yurba::html::render
{
	// made on the first draw and kept with the picture
	image_ptr image_of(const std::shared_ptr<html::svg_picture>& picture);

	// Draws images as background layers and border-image slices, with the GPU copies that drawing them needs.
	class image_painter
	{
		public:
			explicit image_painter(const clip_stack& clips) : m_clips(clips) {}

			void draw(draw_context& ctx, const html::background_layer& layer, image_ptr img);
			void draw_slice(draw_context& ctx, image_ptr img, const html::position& src, const html::position& dst,
			                const html::position& clip, int image_rendering);

			// forgets the textures of vector images that are no longer drawn
			void trim_textures();
			void clear_textures();

			size_t slice_count() const { return m_slices.size(); }

			uint64_t slice_pixels() const;

		private:
			struct slice
			{
					draw::bitmap_ptr source;
					draw::rect rect;
					draw::bitmap_ptr bitmap;
			};

			// A large vector image (an SVG drawn as shapes) that is drawn again within a second: the tiles of one repaint,
			// or every frame of something that animates above it. Drawing the shapes each time tessellates them on the CPU
			// each time, so the second draw makes a texture of the image, on the GPU, and the draws after it copy that. An
			// image that stands still has neither pixels nor a texture.
			struct vector_texture
			{
					std::shared_ptr<vector_source> source;
					UINT width = 0;
					UINT height = 0;
					draw::bitmap_ptr bitmap;
					uint64_t generation = 0;
					ULONGLONG used = 0;
			};

			const clip_stack& m_clips;
			// most recently used first
			std::list<slice> m_slices;
			std::list<vector_texture> m_textures;

			void draw_vector(draw_context& ctx, const html::background_layer& layer, const std::shared_ptr<vector_source>& source,
			                 int width, int height);
			// null: draw the shapes
			draw::bitmap* texture_of(draw_context& ctx, const std::shared_ptr<vector_source>& source, int width, int height);
			draw::bitmap_ptr make_texture(draw_context& ctx, vector_source& source, UINT width, UINT height);
			draw::bitmap_ptr slice_of(draw::context& dc, const draw::bitmap_ptr& source, const draw::rect& rect);
	};
} // namespace yurba::html::render
