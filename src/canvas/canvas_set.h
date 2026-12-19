#pragma once
#include "canvas.h"
#include <map>
#include <memory>
#include <vector>

namespace yurba::html::render
{
	// A container's canvases by their ids, and the way to the process that draws them when there is one.
	class canvas_set
	{
		public:
			explicit canvas_set(container& owner) : m_owner(owner) {}

			// with the sink's canvases; the fonts go back to the container
			void clear();

			// before the first canvas
			void set_sink(std::shared_ptr<container::canvas_sink> sink) { m_sink = std::move(sink); }

			html::uint_ptr create(int width, int height);
			void destroy(html::uint_ptr id);
			canvas* find(html::uint_ptr id) const;

			void run(html::uint_ptr id, const html::canvas_call& call);
			bool read(html::uint_ptr id, int x, int y, int width, int height, std::vector<unsigned char>& pixels);
			bool write(html::uint_ptr id, int x, int y, int width, int height, const unsigned char* pixels);

			std::shared_ptr<void> share(html::uint_ptr id, int width, int height);
			bool take(html::uint_ptr id, const std::shared_ptr<void>& copy);
			// id 0: all of them
			void renew(html::uint_ptr id);

		private:
			container& m_owner;
			std::map<html::uint_ptr, std::unique_ptr<canvas>> m_canvases;
			html::uint_ptr m_next = 1;
			std::shared_ptr<container::canvas_sink> m_sink;

			canvas* remote_canvas(html::uint_ptr id) const;
	};
} // namespace yurba::html::render
