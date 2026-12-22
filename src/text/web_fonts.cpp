#include "web_fonts.h"
#include "font_instance_cache.h"
#include <yurba/html/codec.h>
#include <yurba/html/string_id.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <thread>

namespace yurba::html::render
{
	namespace
	{
		thread_local web_font_deferral* t_deferral = nullptr;
		// see deferral_scope
		thread_local bool t_deferred = false;

		// smaller data is copied, so that it leaves the heap it was made in
		constexpr size_t k_copied_font_size = 128 * 1024;

		using axis_value = std::pair<uint32_t, float>;

		std::map<uint32_t, float> parse_variations(const std::string& text)
		{
			std::map<uint32_t, float> ret;
			for(const auto& item : html::split_string(text, ",", "", ""))
			{
				if(item.find('=') != 4) continue;

				const auto byte = [&](int i)
				{
					return uint32_t(uint8_t(item[i]));
				};

				const uint32_t tag = (byte(0) << 24) | (byte(1) << 16) | (byte(2) << 8) | byte(3);
				ret[tag] = static_cast<float>(atof(item.c_str() + 5));
			}
			return ret;
		}

		// fills in the pending entry
		void download(font_context& ctx, const std::string& url)
		{
			std::string sfnt;
			std::vector<sfnt::axis> axes;
			bool loaded = false;
			{
				std::vector<sfnt::axis> found;
				{
					html::scratch_scope scratch;
					loaded = ctx.load_file(url, sfnt);
					if(loaded) found = sfnt::get_axes(sfnt);
				}
				axes.assign(found.begin(), found.end());
				if(sfnt.size() <= k_copied_font_size) sfnt = std::string(sfnt);
			}

			// forget_failed_web_fonts keeps pending entries; a script's bytes may have filled it (web_font_data)
			std::lock_guard<std::recursive_mutex> lock(ctx.web_lock);
			auto it = ctx.web_files.find(url);
			if(it != ctx.web_files.end() && it->second.pending)
			{
				it->second.sfnt = std::make_shared<const std::string>(std::move(sfnt));
				it->second.axes = std::move(axes);
				it->second.loaded = loaded;
				it->second.pending = false;
				ctx.web_loads++;
			}
			ctx.web_loaded.notify_all();
		}

		// Null if the file can't be loaded, or is deferred. Downloads run outside web_lock; other threads wanting the same file
		// wait unless deferring. Loaded entries never change and are never erased.
		const font_context::web_font_file* get_file(const std::shared_ptr<font_context>& ctx, const std::string& url)
		{
			std::unique_lock<std::recursive_mutex> lock(ctx->web_lock);
			auto it = ctx->web_files.find(url);
			const bool missing = it == ctx->web_files.end();
			if(missing) ctx->web_files[url].pending = true;

			if(t_deferral && (missing || it->second.pending))
			{
				if(missing) std::thread([ctx, url] { download(*ctx, url); }).detach();
				t_deferral->urls.push_back(url);
				t_deferred = true;
				return nullptr;
			}

			if(missing)
			{
				lock.unlock();
				download(*ctx, url);
				lock.lock();
				it = ctx->web_files.find(url);
			}
			else
			{
				// looked up again on each wake: forget_failed_web_fonts may erase a failed entry
				ctx->web_loaded.wait(lock,
				                     [&]
				                     {
										 it = ctx->web_files.find(url);
										 return it == ctx->web_files.end() || !it->second.pending;
									 });
			}
			return it != ctx->web_files.end() && it->second.loaded ? &it->second : nullptr;
		}

		bool can_load(const std::string& format)
		{
			static const char* formats[] = {"woff2",
			                                "woff",
			                                "truetype",
			                                "opentype",
			                                "woff2-variations",
			                                "woff-variations",
			                                "truetype-variations",
			                                "opentype-variations"};
			return format.empty() || std::find(std::begin(formats), std::end(formats), format) != std::end(formats);
		}

		// where a variable font's axes are to be, without those at their default
		std::vector<axis_value> axis_values(const std::vector<sfnt::axis>& axes, const web_face_request& request)
		{
			const std::map<uint32_t, float> settings = parse_variations(request.variations);
			std::vector<axis_value> ret;
			for(const auto& axis : axes)
			{
				float v = 0;
				float step = 0.001f;
				if(auto setting = settings.find(axis.tag); setting != settings.end())
				{
					// rounded so an animated setting makes a face per step, not per frame
					const float range = axis.max_value - axis.min_value;
					v = setting->second;
					step = range >= 100 ? 1.0f : std::max(range / 100, 0.001f);
				}
				else if(axis.tag == sfnt::make_tag("wght"))
				{
					v = float(std::min(std::max(request.weight, request.face.weight_min), request.face.weight_max));
				}
				else if(axis.tag == sfnt::make_tag("opsz"))
				{
					// not rounded: a rounded opsz changes text width
					v = float(request.size);
				}
				else
				{
					continue;
				}

				v = std::round(v / step) * step;
				v = std::min(std::max(v, axis.min_value), axis.max_value);
				if(std::abs(v - axis.default_value) >= step / 2) ret.push_back({axis.tag, v});
			}
			return ret;
		}

		// the font with its axes at these values, from the disk cache if it is there; the font itself if it can't be made
		std::shared_ptr<const std::string> instance_of(const std::shared_ptr<const std::string>& font,
		                                               const std::vector<axis_value>& values, const std::string& variant_key)
		{
			// keyed by the font's hash, not its URL: the file behind a URL can change
			char file_id[48];
			snprintf(file_id, sizeof file_id, "%016llx.%zu",
			         static_cast<unsigned long long>(instance_cache::hash(font->data(), font->size())), font->size());
			// v2: coordinates in F2Dot14
			const std::string key = std::string("v2") + file_id + variant_key;

			std::string instance;
			std::vector<float> fractions;
			if(instance_cache::load(key, instance, fractions)) return std::make_shared<const std::string>(std::move(instance));

			bool made = false;
			std::vector<float> found;
			{
				html::scratch_scope scratch;
				instance = *font;
				made = sfnt::instantiate(instance, values, &found);
			}
			if(!made) return font;

			if(instance.size() <= k_copied_font_size) instance = std::string(instance);
			fractions.assign(found.begin(), found.end());
			instance_cache::store(key, instance, fractions);
			return std::make_shared<const std::string>(std::move(instance));
		}

		web_face make_web_face(font_context& ctx, const std::string& url, const font_context::web_font_file& file,
		                       const web_face_request& request)
		{
			DWRITE_FONT_SIMULATIONS sims = DWRITE_FONT_SIMULATIONS_NONE;
			if(request.synthetic_bold) sims |= DWRITE_FONT_SIMULATIONS_BOLD;
			if(request.synthetic_italic) sims |= DWRITE_FONT_SIMULATIONS_OBLIQUE;

			const std::vector<axis_value> values = axis_values(file.axes, request);
			std::string variant = "|" + std::to_string(sims);
			for(const auto& [tag, value] : values)
			{
				variant += "@" + std::to_string(tag) + "=" + std::to_string(value);
			}

			const std::string key = url + variant;
			{
				std::lock_guard<std::recursive_mutex> lock(ctx.web_lock);
				auto it = ctx.web_faces.find(key);
				if(it != ctx.web_faces.end())
				{
					it->second.used = ++ctx.web_clock;
					return it->second.wf;
				}
			}

			// built outside the lock; if another thread got there first, its face wins
			web_face made;
			made.face = ctx.memory_face(values.empty() ? file.sfnt : instance_of(file.sfnt, values, variant), sims);

			std::lock_guard<std::recursive_mutex> lock(ctx.web_lock);
			auto [it, added] = ctx.web_faces.try_emplace(key);
			if(added)
			{
				it->second.wf = made;
				it->second.instance = !values.empty();
			}
			it->second.used = ++ctx.web_clock;
			made = it->second.wf;
			if(added && !values.empty()) ctx.trim_web_instances();
			return made;
		}

		face_ptr local_face(font_context& ctx, const std::string& name, const web_face_request& request)
		{
			const std::wstring family = html::codec::utf8_to_wide(name);
			if(!ctx.is_installed(family)) return nullptr;

			return ctx.system_face(family, static_cast<DWRITE_FONT_WEIGHT>(std::clamp(request.weight, 1, 999)),
			                       request.synthetic_italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL);
		}
	} // namespace

	deferral_scope::deferral_scope() : m_before(t_deferred)
	{
		t_deferred = false;
	}

	deferral_scope::~deferral_scope()
	{
		t_deferred = t_deferred || m_before;
	}

	bool deferral_scope::deferred() const
	{
		return t_deferred;
	}

	void defer_web_fonts(web_font_deferral* deferral)
	{
		t_deferral = deferral;
	}

	web_font_deferral* deferred_web_fonts()
	{
		return t_deferral;
	}

	bool wait_web_fonts(font_context& ctx, const std::vector<std::string>& urls, int timeout_ms)
	{
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(0, timeout_ms));
		std::unique_lock<std::recursive_mutex> lock(ctx.web_lock);
		return ctx.web_loaded.wait_until(lock, deadline,
		                                 [&]
		                                 {
											 return std::none_of(urls.begin(), urls.end(),
			                                                     [&](const std::string& url)
			                                                     {
																	 auto it = ctx.web_files.find(url);
																	 return it != ctx.web_files.end() && it->second.pending;
																 });
										 });
	}

	web_face load_web_face(const std::shared_ptr<font_context>& ctx, const web_face_request& request)
	{
		for(const auto& src : request.face.src)
		{
			web_face ret;
			if(src.local)
			{
				ret.face = local_face(*ctx, src.url, request);
			}
			else if(can_load(src.format))
			{
				const deferral_scope scope;
				const font_context::web_font_file* file = get_file(ctx, src.url);
				if(scope.deferred())
				{
					// the first loadable source decides; use the fallback until it arrives
					t_deferral->families.insert(request.face.family);
					ret.deferred = true;
					return ret;
				}
				if(file) ret = make_web_face(*ctx, src.url, *file, request);
			}

			if(ret.face) return ret;
		}
		return {};
	}

	std::string font_face_key(const html::font_face& face, bool bold, bool italic)
	{
		std::string key;
		for(const auto& src : face.src)
		{
			key += (src.local ? "local(" : "url(") + src.url + ";" + src.format + ")";
		}

		key += "|" + std::to_string(face.weight_min) + "-" + std::to_string(face.weight_max) + "|" +
		       std::to_string(static_cast<int>(face.style)) + "|" + (bold ? "B" : "-") + (italic ? "I" : "-") + "|";
		for(const auto& r : face.unicode_range)
		{
			key += std::to_string(r.first) + "-" + std::to_string(r.second) + ",";
		}
		return key;
	}
} // namespace yurba::html::render
