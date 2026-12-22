#include "font_instance_cache.h"
#include <yurba/html/render/text.h>
#include <io.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>

namespace yurba::html::render
{
	namespace
	{
		std::mutex g_lock;
		std::wstring g_dir;

		// the start of a file; the fractions and the font follow
		struct file_head
		{
				char magic[4] = {'Y', 'F', 'I', '1'};
				uint32_t fraction_count = 0;
				// of all that follows
				uint64_t hash = 0;
		};

		static_assert(sizeof(file_head) == 16);

		std::wstring cache_dir()
		{
			std::lock_guard<std::mutex> guard(g_lock);
			return g_dir;
		}

		// empty: the cache is off
		std::wstring path_of(const std::string& key)
		{
			const std::wstring dir = cache_dir();
			if(dir.empty()) return {};

			const auto first = static_cast<unsigned long long>(instance_cache::hash(key.data(), key.size(), 1));
			const auto second = static_cast<unsigned long long>(instance_cache::hash(key.data(), key.size(), 2));
			wchar_t name[40];
			swprintf(name, 40, L"%016llx%016llx.yfi", first, second);
			return dir + L"\\" + name;
		}

		std::string read_file(const std::wstring& path)
		{
			FILE* f = nullptr;
			if(_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return {};

			std::string data;
			const long long size = _filelengthi64(_fileno(f));
			if(size > 0 && size < (64ll << 20))
			{
				data.resize(static_cast<size_t>(size));
				if(fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
			}
			fclose(f);
			return data;
		}

		// the write time marks the last use, for trim()
		void touch(const std::wstring& path)
		{
			const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
			HANDLE h = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, share, nullptr, OPEN_EXISTING, 0, nullptr);
			if(h == INVALID_HANDLE_VALUE) return;

			FILETIME now;
			GetSystemTimeAsFileTime(&now);
			SetFileTime(h, nullptr, nullptr, &now);
			CloseHandle(h);
		}

		struct cached_file
		{
				std::filesystem::file_time_type used;
				uint64_t size = 0;
				std::filesystem::path path;

				auto operator<=>(const cached_file&) const = default;
		};

		std::vector<cached_file> files_in(const std::wstring& dir)
		{
			namespace fs = std::filesystem;
			std::vector<cached_file> ret;
			std::error_code ec;
			for(fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
			{
				std::error_code e;
				if(it->is_regular_file(e)) ret.push_back({it->last_write_time(e), it->file_size(e), it->path()});
			}
			return ret;
		}

		// once the folder exceeds max_bytes, drops least recently used files down to 3/4 of it
		void trim(const std::wstring& dir, uint64_t max_bytes)
		{
			std::vector<cached_file> files = files_in(dir);
			uint64_t total = 0;
			for(const auto& f : files)
			{
				total += f.size;
			}
			if(total <= max_bytes) return;

			std::sort(files.begin(), files.end());
			for(const auto& f : files)
			{
				if(total <= max_bytes * 3 / 4) break;

				std::error_code e;
				if(std::filesystem::remove(f.path, e)) total -= f.size;
			}
		}
	} // namespace

	uint64_t instance_cache::hash(const void* data, size_t len, uint64_t seed)
	{
		constexpr uint64_t k = 0x9E3779B97F4A7C15ull;
		const auto* p = static_cast<const unsigned char*>(data);
		uint64_t h = seed ^ (len * k);
		size_t i = 0;
		for(; i + 8 <= len; i += 8)
		{
			uint64_t w;
			memcpy(&w, p + i, 8);
			h = (h ^ (w * k)) * 0xff51afd7ed558ccdull;
			h ^= h >> 29;
		}

		uint64_t w = 0;
		memcpy(&w, p + i, len - i);
		h = (h ^ (w * k)) * 0xc4ceb9fe1a85ec53ull;
		return h ^ (h >> 32);
	}

	bool instance_cache::load(const std::string& key, std::string& font, std::vector<float>& fractions)
	{
		const std::wstring path = path_of(key);
		if(path.empty()) return false;

		const std::string data = read_file(path);
		file_head head;
		if(data.size() < sizeof(head) || memcmp(data.data(), head.magic, sizeof(head.magic)) != 0) return false;
		memcpy(&head, data.data(), sizeof(head));

		const char* body = data.data() + sizeof(head);
		const size_t body_size = data.size() - sizeof(head);
		if(head.fraction_count > body_size / sizeof(float) || hash(body, body_size) != head.hash) return false;

		const size_t fraction_bytes = head.fraction_count * sizeof(float);
		fractions.resize(head.fraction_count);
		if(fraction_bytes) memcpy(fractions.data(), body, fraction_bytes);
		font.assign(body + fraction_bytes, body_size - fraction_bytes);
		touch(path);
		return !font.empty();
	}

	void instance_cache::store(const std::string& key, const std::string& font, const std::vector<float>& fractions)
	{
		const std::wstring path = path_of(key);
		if(path.empty() || font.empty()) return;

		std::string body(reinterpret_cast<const char*>(fractions.data()), fractions.size() * sizeof(float));
		body.append(font);

		file_head head;
		head.fraction_count = static_cast<uint32_t>(fractions.size());
		head.hash = hash(body.data(), body.size());

		// written under a temporary name so readers never see half a file
		const std::wstring tmp = path + L"." + std::to_wstring(GetCurrentThreadId());
		FILE* f = nullptr;
		if(_wfopen_s(&f, tmp.c_str(), L"wb") != 0 || !f) return;

		bool ok = fwrite(&head, sizeof(head), 1, f) == 1 && fwrite(body.data(), 1, body.size(), f) == body.size();
		ok = fclose(f) == 0 && ok;
		if(!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(tmp.c_str());
	}

	void set_font_instance_cache(const std::wstring& dir, uint64_t max_bytes)
	{
		{
			std::lock_guard<std::mutex> guard(g_lock);
			g_dir = dir;
		}
		if(dir.empty()) return;

		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		std::thread([dir, max_bytes] { trim(dir, max_bytes); }).detach();
	}

	void clear_font_instance_cache()
	{
		const std::wstring dir = cache_dir();
		if(dir.empty()) return;

		for(const auto& f : files_in(dir))
		{
			std::error_code ec;
			std::filesystem::remove(f.path, ec);
		}
	}
} // namespace yurba::html::render
