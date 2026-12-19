#include <yurba/html/render/text.h>
#include <algorithm>
#include <atomic>
#include <cstring>

namespace yurba::html::render
{
	namespace
	{
		// the streams own the data; DirectWrite's own in-memory loader never frees files
		class memory_stream : public IDWriteFontFileStream
		{
			public:
				explicit memory_stream(std::shared_ptr<const std::string> data) : m_data(std::move(data)) {}

				HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** obj) override
				{
					if(riid != __uuidof(IUnknown) && riid != __uuidof(IDWriteFontFileStream))
					{
						*obj = nullptr;
						return E_NOINTERFACE;
					}

					*obj = static_cast<IDWriteFontFileStream*>(this);
					AddRef();
					return S_OK;
				}

				ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }

				ULONG STDMETHODCALLTYPE Release() override
				{
					const ULONG left = --m_refs;
					if(!left) delete this;
					return left;
				}

				HRESULT STDMETHODCALLTYPE ReadFileFragment(void const** start, UINT64 offset, UINT64 size, void** context) override
				{
					*context = nullptr;
					if(offset > m_data->size() || size > m_data->size() - offset)
					{
						*start = nullptr;
						return E_FAIL;
					}

					*start = m_data->data() + offset;
					return S_OK;
				}

				void STDMETHODCALLTYPE ReleaseFileFragment(void*) override {}

				HRESULT STDMETHODCALLTYPE GetFileSize(UINT64* size) override
				{
					*size = m_data->size();
					return S_OK;
				}

				HRESULT STDMETHODCALLTYPE GetLastWriteTime(UINT64* time) override
				{
					*time = 0;
					return E_NOTIMPL;
				}

			private:
				std::atomic<ULONG> m_refs{1};
				std::shared_ptr<const std::string> m_data;
		};

		class memory_loader : public IDWriteFontFileLoader
		{
			public:
				HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** obj) override
				{
					if(riid != __uuidof(IUnknown) && riid != __uuidof(IDWriteFontFileLoader))
					{
						*obj = nullptr;
						return E_NOINTERFACE;
					}

					*obj = static_cast<IDWriteFontFileLoader*>(this);
					AddRef();
					return S_OK;
				}

				ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }

				ULONG STDMETHODCALLTYPE Release() override
				{
					const ULONG left = --m_refs;
					if(!left) delete this;
					return left;
				}

				HRESULT STDMETHODCALLTYPE CreateStreamFromKey(void const* key, UINT32 size, IDWriteFontFileStream** stream) override
				{
					*stream = nullptr;
					uint64_t id = 0;
					if(!key || size != sizeof(id)) return E_INVALIDARG;
					memcpy(&id, key, sizeof(id));

					std::shared_ptr<const std::string> data = find(id);
					if(!data) return E_FAIL;

					*stream = new memory_stream(std::move(data));
					return S_OK;
				}

				uint64_t add(const std::shared_ptr<const std::string>& data)
				{
					std::lock_guard<std::mutex> guard(m_lock);
					if(m_files.size() >= m_trim_at)
					{
						std::erase_if(m_files, [](const auto& f) { return f.second.expired(); });
						m_trim_at = std::max<size_t>(64, m_files.size() * 2);
					}

					const uint64_t id = m_next++;
					m_files.emplace(id, data);
					return id;
				}

			private:
				std::atomic<ULONG> m_refs{1};
				std::mutex m_lock;
				std::unordered_map<uint64_t, std::weak_ptr<const std::string>> m_files;
				uint64_t m_next = 1;
				size_t m_trim_at = 64;

				std::shared_ptr<const std::string> find(uint64_t id)
				{
					std::lock_guard<std::mutex> guard(m_lock);
					auto it = m_files.find(id);
					return it != m_files.end() ? it->second.lock() : nullptr;
				}
		};
	} // namespace

	ComPtr<IDWriteFontFileLoader> new_memory_loader()
	{
		ComPtr<IDWriteFontFileLoader> ret;
		ret.Attach(new memory_loader());
		return ret;
	}

	uint64_t memory_loader_add(IDWriteFontFileLoader* loader, const std::shared_ptr<const std::string>& data)
	{
		return loader ? static_cast<memory_loader*>(loader)->add(data) : 0;
	}
} // namespace yurba::html::render
