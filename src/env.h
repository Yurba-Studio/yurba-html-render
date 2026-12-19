#pragma once
#include <windows.h>

namespace yurba::html::render
{
	// the environment variable starts with value
	inline bool env_is(const char* name, char value)
	{
		char text[8] = {};
		return GetEnvironmentVariableA(name, text, sizeof(text)) && text[0] == value;
	}
} // namespace yurba::html::render
