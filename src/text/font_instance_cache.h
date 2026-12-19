#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Variable font instances cached on disk: instancing a big font takes ~8 ms and a page can need twenty (per weight, and per
// size with an opsz axis).
namespace yurba::html::render::instance_cache
{
	uint64_t hash(const void* data, size_t len, uint64_t seed = 0);

	// fractions: where the axes are, as sfnt::instantiate() gives them
	bool load(const std::string& key, std::string& font, std::vector<float>& fractions);
	void store(const std::string& key, const std::string& font, const std::vector<float>& fractions);
} // namespace yurba::html::render::instance_cache
