// Conversion between the character set of a column or connection and UTF-16.

#ifdef _WINDOWS
#include <windows.h>
#else
#include <errno.h>
#include <iconv.h>
#include <langinfo.h>
#include <string.h>
#include <map>
#include <mutex>
#include <string>
#endif
#include <string.h>
#include <vector>
#include "WideCodec.h"

#ifdef _WINDOWS
extern UINT codePage; // from Main.cpp
#endif

namespace IscDbcLibrary {

enum { CHARSET_UNICODE_FSS = 3, CHARSET_UTF8 = 4 };

int getCharsetSize( int charsetCode );		// as in IscDbc.h

static const WideChar REPLACEMENT = 0xfffd;

static size_t copyAscii( const char *from, size_t length, WideChar *to )
{
	size_t n = 0;
	for ( ; n < length && !( from[n] & 0x80 ); ++n )
		to[n] = (unsigned char)from[n];
	return n;
}

static size_t copyAscii( const WideChar *from, size_t length, char *to, size_t size )
{
	size_t n = 0;
	for ( ; n < length && n < size && from[n] < 0x80; ++n )
		to[n] = (char)from[n];
	return n;
}

// UNICODE_FSS is the old form of UTF-8 with at most 3 bytes. A character above
// U+FFFF is stored there as its two surrogates.
static size_t utf8ToWide( const unsigned char *from, size_t length, WideChar *to, bool fss )
{
	WideChar *out = to;

	for ( size_t i = 0; i < length; )
	{
		const unsigned char first = from[i];
		int trail = 0;
		unsigned int c = first, lowest = 0;

		if ( first >= 0xf0 && first <= 0xf4 && !fss )
			trail = 3, c = first & 0x07, lowest = 0x10000;
		else if ( ( first & 0xf0 ) == 0xe0 )
			trail = 2, c = first & 0x0f, lowest = 0x800;
		else if ( ( first & 0xe0 ) == 0xc0 )
			trail = 1, c = first & 0x1f, lowest = 0x80;

		bool valid = first < 0x80 || ( trail && trail < length - i );
		for ( int n = 1; valid && n <= trail; ++n )
		{
			valid = ( from[i + n] & 0xc0 ) == 0x80;
			c = ( c << 6 ) | ( from[i + n] & 0x3f );
		}

		if ( !valid || c < lowest || c > 0x10ffff || ( c >= 0xd800 && c <= 0xdfff && !fss ) )
		{
			*out++ = REPLACEMENT;
			++i;
			continue;
		}

		i += trail + 1;
		if ( c > 0xffff )
		{
			*out++ = (WideChar)( 0xd7c0 + ( c >> 10 ) );
			*out++ = (WideChar)( 0xdc00 | ( c & 0x3ff ) );
		}
		else
			*out++ = (WideChar)c;
	}

	return out - to;
}

static size_t wideToUtf8( const WideChar *from, size_t length, char *to, size_t size, bool fss, bool *lossy )
{
	size_t used = 0;

	for ( size_t i = 0; i < length; )
	{
		unsigned int c = from[i++];

		if ( !fss && isHighSurrogate( c ) && i < length && isLowSurrogate( from[i] ) )
			c = 0x10000 + ( ( c & 0x3ff ) << 10 ) + ( from[i++] & 0x3ff );
		else if ( !fss && c >= 0xd800 && c <= 0xdfff )
		{
			c = '?';
			if ( lossy )
				*lossy = true;
		}

		const int bytes = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
		if ( size - used < (size_t)bytes )
			break;

		if ( bytes == 1 )
			to[used++] = (char)c;
		else
		{
			static const unsigned char lead[] = { 0, 0, 0xc0, 0xe0, 0xf0 };
			to[used++] = (char)( lead[bytes] | ( c >> ( 6 * ( bytes - 1 ) ) ) );
			for ( int n = bytes - 2; n >= 0; --n )
				to[used++] = (char)( 0x80 | ( ( c >> ( 6 * n ) ) & 0x3f ) );
		}
	}

	return used;
}

#ifdef _WINDOWS

enum { CODE_PAGE_GB18030 = 54936 };

// 0 for NONE and the like, and if Windows doesn't have it
static UINT codePageOf( int charset )
{
	static const struct { int charset; UINT codePage; } pages[] = {
		{ 5, 932 }, { 6, 20932 }, { 9, 737 }, { 10, 437 }, { 11, 850 }, { 12, 865 }, { 13, 860 },
		{ 14, 863 }, { 15, 775 }, { 16, 858 }, { 17, 862 }, { 18, 864 }, { 21, 28591 }, { 22, 28592 },
		{ 23, 28593 }, { 34, 28594 }, { 35, 28595 }, { 36, 28596 }, { 37, 28597 }, { 38, 28598 },
		{ 39, 28599 }, { 40, 28603 }, { 44, 949 }, { 45, 852 }, { 46, 857 }, { 47, 861 }, { 48, 866 },
		{ 49, 869 }, { 51, 1250 }, { 52, 1251 }, { 53, 1252 }, { 54, 1253 }, { 55, 1254 }, { 56, 950 },
		{ 57, 936 }, { 58, 1255 }, { 59, 1256 }, { 60, 1257 }, { 63, 20866 }, { 64, 21866 },
		{ 65, 1258 }, { 66, 874 }, { 67, 936 }, { 68, 932 }, { 69, CODE_PAGE_GB18030 }
	};

	for ( size_t i = 0; i < sizeof( pages ) / sizeof( *pages ); ++i )
		if ( pages[i].charset == charset )
			return IsValidCodePage( pages[i].codePage ) ? pages[i].codePage : 0;
	return 0;
}

static size_t systemToWide( int charset, bool own, const char *from, size_t length, WideChar *to )
{
	const UINT ownPage = own ? codePageOf( charset ) : 0;
	return MultiByteToWideChar( ownPage ? ownPage : codePage, 0, from, (int)length, to, (int)length );
}

static size_t wideToSystem( int charset, bool own, const WideChar *from, size_t length, char *to, size_t size, bool *lossy )
{
	const UINT ownPage = own ? codePageOf( charset ) : 0;
	const UINT page = ownPage ? ownPage : codePage;
	// GB18030 has every character, and Windows refuses these parameters for it
	const bool detect = ownPage && ownPage != CODE_PAGE_GB18030;
	const DWORD flags = detect ? WC_NO_BEST_FIT_CHARS : 0;
	const char *replacement = detect ? "?" : NULL;
	BOOL replaced = FALSE;

	while ( length )
	{
		const size_t needed = WideCharToMultiByte( page, flags, from, (int)length, NULL, 0, replacement, detect ? &replaced : NULL );
		if ( needed <= size )
		{
			const size_t written = needed ? WideCharToMultiByte( page, flags, from, (int)length, to, (int)size, replacement, detect ? &replaced : NULL ) : 0;
			if ( replaced && lossy )
				*lossy = true;
			return written;
		}

		// Leave out as many characters as cannot fit in any case, and look again
		length -= ( needed - size + WideCodec::MAX_BYTES_PER_UNIT - 1 ) / WideCodec::MAX_BYTES_PER_UNIT;
		if ( length && isHighSurrogate( from[length - 1] ) )
			--length;
	}
	return 0;
}

#else

static const char * iconvName( int charset )
{
	static const struct { int charset; const char *name; } names[] = {
		{ 5, "SHIFT_JIS" }, { 6, "EUC-JP" }, { 9, "CP737" }, { 10, "CP437" }, { 11, "CP850" },
		{ 12, "CP865" }, { 13, "CP860" }, { 14, "CP863" }, { 15, "CP775" }, { 16, "CP858" },
		{ 17, "CP862" }, { 18, "CP864" }, { 21, "ISO-8859-1" }, { 22, "ISO-8859-2" },
		{ 23, "ISO-8859-3" }, { 34, "ISO-8859-4" }, { 35, "ISO-8859-5" }, { 36, "ISO-8859-6" },
		{ 37, "ISO-8859-7" }, { 38, "ISO-8859-8" }, { 39, "ISO-8859-9" }, { 40, "ISO-8859-13" },
		{ 44, "CP949" }, { 45, "CP852" }, { 46, "CP857" }, { 47, "CP861" }, { 48, "CP866" },
		{ 49, "CP869" }, { 51, "CP1250" }, { 52, "CP1251" }, { 53, "CP1252" }, { 54, "CP1253" },
		{ 55, "CP1254" }, { 56, "BIG5" }, { 57, "EUC-CN" }, { 58, "CP1255" }, { 59, "CP1256" },
		{ 60, "CP1257" }, { 63, "KOI8-R" }, { 64, "KOI8-U" }, { 65, "CP1258" }, { 66, "TIS-620" },
		{ 67, "GBK" }, { 69, "GB18030" },
#ifdef __GLIBC__
		{ 68, "IBM943" }
#else
		{ 68, "CP932" }		// nearly the same, and known everywhere
#endif
	};

	for ( size_t i = 0; i < sizeof( names ) / sizeof( *names ); ++i )
		if ( names[i].charset == charset )
			return names[i].name;

	// NONE and the like: the bytes are in the character set of whoever wrote them.
	// A program that never calls setlocale() has the "C" locale, which only knows
	// ASCII. UTF-8 is the better guess then.
	const char *name = nl_langinfo( CODESET );
	if ( !name || !*name || !strcmp( name, "ANSI_X3.4-1968" ) || !strcmp( name, "US-ASCII" ) )
		return "UTF-8";
	return name;
}

// Opening a converter is slow, so they are kept for the next use. This is not done with
// thread_local: its destructors would keep the driver from being unloaded.
class ConverterPool
{
	std::mutex mutex;
	std::map<std::string, std::vector<iconv_t> > unused;

public:
	~ConverterPool()
	{
		for ( auto &entry : unused )
			for ( iconv_t converter : entry.second )
				iconv_close( converter );
	}

	iconv_t get( const std::string &to, const std::string &from )
	{
		{
			std::lock_guard<std::mutex> lock( mutex );
			std::vector<iconv_t> &list = unused[to + "<" + from];
			if ( !list.empty() )
			{
				const iconv_t converter = list.back();
				list.pop_back();
				return converter;
			}
		}
		return iconv_open( to.c_str(), from.c_str() );
	}

	void put( const std::string &to, const std::string &from, iconv_t converter )
	{
		iconv( converter, NULL, NULL, NULL, NULL );
		std::lock_guard<std::mutex> lock( mutex );
		unused[to + "<" + from].push_back( converter );
	}
};

static ConverterPool converterPool;

static const char * utf16Name()
{
	const unsigned short one = 1;
	return *(const char*)&one ? "UTF-16LE" : "UTF-16BE";
}

class Converter
{
	const std::string to, from;
	const iconv_t converter;

public:
	Converter( const char *toName, const char *fromName )
		: to( toName ), from( fromName ), converter( converterPool.get( to, from ) ) {}
	~Converter() { if ( isOpen() ) converterPool.put( to, from, converter ); }
	Converter( const Converter& ) = delete;
	Converter& operator=( const Converter& ) = delete;

	bool isOpen() const { return converter != (iconv_t)-1; }
	size_t convert( char **in, size_t *left, char **out, size_t *room ) const
	{
		return iconv( converter, in, left, out, room );
	}
	void reset() const { iconv( converter, NULL, NULL, NULL, NULL ); }
	// Writes a character that was held back because an accent could follow, as in WIN1255 and WIN1258
	void flush( char **out, size_t *room ) const { iconv( converter, NULL, NULL, out, room ); }
};

static bool isUtf8( const char *name )
{
	return !strcasecmp( name, "UTF-8" ) || !strcasecmp( name, "UTF8" );
}

static size_t systemToWide( int charset, bool, const char *from, size_t length, WideChar *to )
{
	const char *name = iconvName( charset );
	if ( isUtf8( name ) )
		return utf8ToWide( (const unsigned char*)from, length, to, false );

	const Converter converter( utf16Name(), name );
	char *in = (char*)from, *out = (char*)to;
	size_t left = length, room = length * sizeof( WideChar );

	while ( left )
	{
		if ( converter.isOpen() && converter.convert( &in, &left, &out, &room ) != (size_t)-1 )
			break;
		if ( !left || room < sizeof( WideChar ) )
			break;

		// Not valid here. Without a converter only ASCII is known.
		if ( converter.isOpen() )
			converter.flush( &out, &room );
		if ( room < sizeof( WideChar ) )
			break;
		*(WideChar*)out = *in & 0x80 ? REPLACEMENT : (WideChar)*in;
		out += sizeof( WideChar );
		room -= sizeof( WideChar );
		++in;
		--left;
	}

	if ( converter.isOpen() )
		converter.flush( &out, &room );
	return (WideChar*)out - to;
}

static size_t wideToSystem( int charset, bool, const WideChar *from, size_t length, char *to, size_t size, bool *lossy )
{
	const char *name = iconvName( charset );
	if ( isUtf8( name ) )
		return wideToUtf8( from, length, to, size, false, lossy );

	const Converter converter( name, utf16Name() );
	char *in = (char*)from, *out = to;
	size_t left = length * sizeof( WideChar ), room = size;
	bool single = false;

	while ( left && room )
	{
		const WideChar *c = (const WideChar*)in;
		const bool pair = left > sizeof( WideChar ) && isHighSurrogate( c[0] ) && isLowSurrogate( c[1] );
		const size_t unit = pair ? 2 * sizeof( WideChar ) : sizeof( WideChar );

		if ( converter.isOpen() && single )
		{
			char character[16];
			char *oneIn = in, *oneOut = character;
			size_t oneLeft = unit, oneRoom = sizeof( character );
			const size_t result = converter.convert( &oneIn, &oneLeft, &oneOut, &oneRoom );
			if ( result != (size_t)-1 )
			{
				const size_t bytes = oneOut - character;
				if ( bytes > room )
					break;
				if ( result && lossy )
					*lossy = true;
				memcpy( out, character, bytes );
				out += bytes;
				room -= bytes;
				in += unit;
				left -= unit;
				continue;
			}
		}
		else if ( converter.isOpen() )
		{
			char *newIn = in, *newOut = out;
			size_t newLeft = left, newRoom = room;
			const size_t result = converter.convert( &newIn, &newLeft, &newOut, &newRoom );
			if ( result == (size_t)-1 && errno == E2BIG )
			{
				// What was converted before the room ran out differs: macOS does not
				// always write what it has taken. So start again from here.
				converter.reset();
				single = true;
				continue;
			}
			in = newIn;
			left = newLeft;
			out = newOut;
			room = newRoom;
			if ( result != (size_t)-1 )
			{
				if ( result && lossy )		// something similar was used instead
					*lossy = true;
				break;
			}
			if ( in != (const char*)c )
				continue;		// look at the character that it stopped at
		}

		if ( *c >= 0x80 && lossy )
			*lossy = true;
		*out++ = *c < 0x80 ? (char)*c : '?';
		--room;
		in += unit;
		left -= unit;
	}

	return out - to;
}

#endif

size_t WideCodec::toWide( const char *from, size_t length, WideChar *to ) const
{
	// Every character set of Firebird has ASCII in it
	const size_t ascii = copyAscii( from, length, to );
	if ( ascii == length )
		return length;

	from += ascii;
	length -= ascii;
	to += ascii;

	if ( charsetCode == CHARSET_UTF8 || charsetCode == CHARSET_UNICODE_FSS )
		return ascii + utf8ToWide( (const unsigned char*)from, length, to, charsetCode == CHARSET_UNICODE_FSS );
	return ascii + systemToWide( charsetCode, own, from, length, to );
}

size_t WideCodec::countCharacters( const char *text, size_t length ) const
{
	size_t count = 0;
	if ( charsetCode == CHARSET_UTF8 || charsetCode == CHARSET_UNICODE_FSS )
	{
		for ( size_t i = 0; i < length; ++i )
			count += ( text[i] & 0xc0 ) != 0x80;
		return count;
	}

	std::vector<WideChar> wide( length + 1 );
	const size_t units = toWide( text, length, wide.data() );
	for ( size_t i = 0; i < units; ++i )
		count += !( i && isLowSurrogate( wide[i] ) && isHighSurrogate( wide[i - 1] ) );
	return count;
}

// The number of bytes of a character by its first bytes, at most length. This needs no
// converter: on Windows there is none for a character set that is not the system's.
static size_t characterBytes( int charset, const char *text, size_t length )
{
	const unsigned char lead = (unsigned char)text[0];
	size_t size = 1;

	switch ( charset )
	{
	case CHARSET_UTF8:
	case CHARSET_UNICODE_FSS:
		{
			const size_t expected = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
			while ( size < expected && size < length && ( text[size] & 0xc0 ) == 0x80 )
				++size;
			return size;
		}
	case 5:		// SJIS_0208
	case 68:	// CP943C, which also has characters of one byte above ASCII
		size = ( lead >= 0x81 && lead <= 0x9f ) || ( lead >= 0xe0 && lead <= 0xfc ) ? 2 : 1;
		break;
	case 69:	// GB18030
		if ( lead >= 0x81 )
			size = length > 1 && text[1] >= '0' && text[1] <= '9' ? 4 : 2;
		break;
	default:
		size = lead >= 0x81 && getCharsetSize( charset ) == 2 ? 2 : 1;
	}
	return size < length ? size : length;
}

size_t WideCodec::bytesOfCharacters( const char *text, size_t length, size_t characters ) const
{
	if ( length <= characters )
		return length;

	size_t pos = 0;
	for ( ; pos < length && characters; --characters )
		pos += characterBytes( charsetCode, text + pos, length - pos );
	return pos;
}

size_t WideCodec::fromWide( const WideChar *from, size_t length, char *to, size_t size, bool *lossy ) const
{
	const size_t ascii = copyAscii( from, length, to, size );
	if ( ascii == length || ascii == size )
		return ascii;

	from += ascii;
	length -= ascii;
	to += ascii;
	size -= ascii;

	if ( charsetCode == CHARSET_UTF8 || charsetCode == CHARSET_UNICODE_FSS )
		return ascii + wideToUtf8( from, length, to, size, charsetCode == CHARSET_UNICODE_FSS, lossy );
	return ascii + wideToSystem( charsetCode, own, from, length, to, size, lossy );
}

}; // end namespace IscDbcLibrary
