// Conversion between the character set of a column or connection and UTF-16,
// which is what ODBC calls SQL_C_WCHAR and passes to the ...W functions.

#ifndef _WIDECODEC_H_
#define _WIDECODEC_H_

#include <stddef.h>

namespace IscDbcLibrary {

// A UTF-16 code unit, the same as SQLWCHAR. wchar_t has 4 bytes on Linux and macOS.
#ifdef _WINDOWS
typedef wchar_t			WideChar;
#else
typedef unsigned short	WideChar;
#endif

inline bool isHighSurrogate( WideChar c ) { return ( c & 0xfc00 ) == 0xd800; }
inline bool isLowSurrogate( WideChar c ) { return ( c & 0xfc00 ) == 0xdc00; }

// The number of code units before the terminator, at most maxLength.
inline size_t wideLength( const WideChar *text, size_t maxLength = (size_t)-1 )
{
	size_t length = 0;
	while ( length < maxLength && text[length] )
		++length;
	return length;
}

class WideCodec
{
public:
	// charset is the number of a Firebird character set. NONE, and any character set
	// that has no conversion here, is the one of the system: the ANSI code page on
	// Windows, elsewhere the one of the locale, or UTF-8 when no locale is set.
	//
	// On Windows, the ANSI code page is also taken for all others but UTF8 and UNICODE_FSS,
	// unless ownCharset is set (COLUMNCHARSET=Y): there are databases with text that does
	// not match the declared character set, which would be read differently.
	explicit WideCodec( int charset = 0, bool ownCharset = false ) : charsetCode( charset ), own( ownCharset ) {}

	// More bytes than this are never needed for a UTF-16 code unit
	enum { MAX_BYTES_PER_UNIT = 4 };

	// Writes at most length code units, and returns how many. A byte that is not
	// valid becomes U+FFFD. Nothing is terminated.
	size_t toWide( const char *from, size_t length, WideChar *to ) const;

	// Writes only whole characters, at most size bytes, and returns how many bytes.
	// Sets lossy, if given, when a character does not exist in the character set; it
	// becomes '?' then. On Windows that is only detected for UTF8 and UNICODE_FSS, and
	// for the others with ownCharset.
	size_t fromWide( const WideChar *from, size_t length, char *to, size_t size, bool *lossy = NULL ) const;

	// Characters above U+FFFF, which are two code units, count as one
	size_t countCharacters( const char *text, size_t length ) const;

	// The number of bytes that the first characters take, or length if there are not more
	size_t bytesOfCharacters( const char *text, size_t length, size_t characters ) const;

private:
	int charsetCode;
	bool own;
};

}; // end namespace IscDbcLibrary

#endif // _WIDECODEC_H_
