#pragma once
#include <yurba/html/render/base.h>
#include <cstdint>
#include <vector>

namespace yurba::html::render
{
	// The hdc of the drawing functions; dc is between begin_draw() and end_draw() on target. scale: device px per CSS px.
	class draw_context
	{
		public:
			// [0] is the root; the others are groups
			struct target
			{
					draw::bitmap_ptr bitmap;
					// device position in the root
					float x = 0;
					float y = 0;
					// used part; a group bitmap can be larger
					UINT w = 0;
					UINT h = 0;
			};

			// by container clip id
			struct pushed_clip
			{
					uint64_t id;
					// push_layer, else push_clip
					bool layer;
			};

			// box in CSS px
			struct deferred_backdrop
			{
					html::css_filter filter;
					html::position border_box;
					html::border_radiuses radius;
					draw::matrix world;
					double scale = 1;
			};

			draw_context(draw::context& dc, draw::bitmap_ptr bitmap, double scale, const draw::rect& clip);
			~draw_context();

			draw::context& dc() const { return *m_dc; }

			bool opaque() const { return m_opaque; }

			uint64_t serial() const { return m_serial; }

			double scale() const { return m_scale; }

			// tags cached GPU resources; when lost(), nothing made now is kept
			uint64_t generation() const { return m_generation; }

			bool lost() const { return m_generation != draw::device::get().generation(); }

			bool over_opaque_fill(const draw::rect& device_rect) const;

			draw::matrix target_matrix(const draw::matrix& m) const;

			void apply_world() { m_dc->set_transform(target_matrix(world)); }

			const target& current() const { return targets.back(); }

			void pop_clips(size_t keep);

			// composited video overlay: painting is skipped until draw_media for this player
			const void* skip_until = nullptr;

			// opaque-filled areas of a transparent root, device px; text there may use ClearType
			std::vector<draw::rect> opaque_fills;

			// CSS px -> root device px; world includes layer transforms
			draw::matrix base;
			draw::matrix world;
			// root device px
			draw::rect paint_clip;

			std::vector<target> targets;
			std::vector<pushed_clip> pushed;
			// backdrop filters are kept here instead of drawn when the drawing is composited later
			std::vector<deferred_backdrop>* backdrops = nullptr;

		private:
			draw::context* m_dc;
			double m_scale;
			uint64_t m_serial;
			uint64_t m_generation;
			bool m_opaque;
	};
} // namespace yurba::html::render
