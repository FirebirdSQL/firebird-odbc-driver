#pragma once
#include <stddef.h>

namespace IscDbcLibrary {

// A null destination measures the entire encoded text. When writing, capacity
// includes every writable byte. Never split a scalar or append a NUL past it.
// Firebird UNICODE_FSS accepts only the basic multilingual plane.
inline size_t encodeUnicode(char* dest, const wchar_t* src, size_t capacity, bool bmpOnly)
{
	if (!src) return 0;
	size_t written = 0;
	while (*src)
	{
		unsigned int cp = (unsigned int)*src++;
		// Native wchar_t may contain UTF-16 pairs or full Unicode scalars.
		if (!bmpOnly && cp >= 0xd800 && cp <= 0xdbff && *src >= 0xdc00 && *src <= 0xdfff)
			cp = 0x10000 + ((cp - 0xd800) << 10) + (*src++ - 0xdc00);
		else if ((cp >= 0xd800 && cp <= 0xdfff) || cp > (bmpOnly ? 0xffffu : 0x10ffffu))
		{
			if (!dest) return (size_t)-1;
			break;
		}

		const size_t width = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
		if (written > (size_t)-1 - width) return (size_t)-1;
		if (dest)
		{
			if (width > capacity - written) break;
			for (size_t i = width - 1; i; --i)
			{
				dest[written + i] = (char)(0x80 | (cp & 0x3f));
				cp >>= 6;
			}
			static const unsigned char prefix[] = {0, 0, 0xc0, 0xe0, 0xf0};
			dest[written] = (char)(prefix[width] | cp);
		}
		written += width;
	}
	if (dest && written < capacity) dest[written] = 0;
	return written;
}

} // namespace IscDbcLibrary
