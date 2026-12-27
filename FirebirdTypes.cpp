// The C types of FirebirdOdbc.h and their text form.

#include <stdio.h>
#include <string.h>
#include <cstdint>
#include "FirebirdTypes.h"

namespace OdbcJdbcLibrary {

static const char * const invalidNumber = "22018";
static const char * const outOfRange = "22003";
static const char * const invalidDateTime = "22007";
static const char * const lostDigits = "22008";

// Not every compiler has a type with 128 bits
struct Unsigned128
{
	uint64_t high = 0;
	uint64_t low = 0;

	bool isZero() const { return !high && !low; }

	bool less( const Unsigned128 & other ) const
	{
		return high != other.high ? high < other.high : low < other.low;
	}

	// this = this * 10 + digit, false if there is no room
	bool append( unsigned digit )
	{
		uint64_t parts[4] = { low & 0xFFFFFFFF, low >> 32, high & 0xFFFFFFFF, high >> 32 };
		uint64_t carry = digit;
		for ( auto & part : parts )
		{
			carry += part * 10;
			part = carry & 0xFFFFFFFF;
			carry >>= 32;
		}
		if ( carry )
			return false;
		low = parts[1] << 32 | parts[0];
		high = parts[3] << 32 | parts[2];
		return true;
	}

	// Divides by 10 and returns the last digit
	unsigned removeDigit()
	{
		uint64_t parts[4] = { high >> 32, high & 0xFFFFFFFF, low >> 32, low & 0xFFFFFFFF };
		uint64_t rest = 0;
		for ( auto & part : parts )
		{
			rest = rest << 32 | part;
			part = rest / 10;
			rest %= 10;
		}
		high = parts[0] << 32 | parts[1];
		low = parts[2] << 32 | parts[3];
		return (unsigned)rest;
	}

	std::string toText() const
	{
		Unsigned128 rest = *this;
		std::string text;
		do
			text.insert( text.begin(), (char)( '0' + rest.removeDigit() ) );
		while ( !rest.isZero() );
		return text;
	}

	void negate()
	{
		low = ~low + 1;
		high = ~high + ( low ? 0 : 1 );
	}
};

static bool isDigit( char c )
{
	return c >= '0' && c <= '9';
}

static bool sameWord( const std::string & text, size_t start, const char * word )
{
	const size_t length = strlen( word );
	if ( text.size() - start != length )
		return false;
	for ( size_t n = 0; n < length; ++n )
	{
		const char c = text[start + n];
		if ( ( c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c ) != word[n] )
			return false;
	}
	return true;
}

// Reads [+-]digits[.digits][E[+-]digits]. The value is digits * 10^exponent.
static const char * readNumber( const std::string & text, bool & negative, Unsigned128 & digits, int & exponent )
{
	size_t n = 0;
	negative = false;
	exponent = 0;

	if ( n < text.size() && ( text[n] == '+' || text[n] == '-' ) )
		negative = text[n++] == '-';

	bool any = false;
	bool fraction = false;
	for ( ; n < text.size() && ( isDigit( text[n] ) || ( text[n] == '.' && !fraction ) ); ++n )
	{
		if ( text[n] == '.' )
		{
			fraction = true;
			continue;
		}
		any = true;
		if ( !digits.append( text[n] - '0' ) )
			return outOfRange;
		if ( fraction )
			--exponent;
	}
	if ( !any )
		return invalidNumber;

	if ( n < text.size() && ( text[n] == 'E' || text[n] == 'e' ) )
	{
		bool negativeExponent = false;
		if ( ++n < text.size() && ( text[n] == '+' || text[n] == '-' ) )
			negativeExponent = text[n++] == '-';
		if ( n == text.size() )
			return invalidNumber;
		int value = 0;
		for ( ; n < text.size() && isDigit( text[n] ); ++n )
			if ( ( value = value * 10 + text[n] - '0' ) > 100000 )
				return outOfRange;
		exponent += negativeExponent ? -value : value;
	}
	return n == text.size() ? NULL : invalidNumber;
}

static const int maxInt128Scale = 38;

static const char * readInt128( const std::string & text, SQL_FB_INT128_STRUCT & value )
{
	bool negative;
	int exponent;
	Unsigned128 digits;

	if ( const char * state = readNumber( text, negative, digits, exponent ) )
		return state;
	for ( ; exponent > 0 && !digits.isZero(); --exponent )
		if ( !digits.append( 0 ) )
			return outOfRange;
	if ( exponent < -maxInt128Scale )
		return outOfRange;

	Unsigned128 limit;	// one more for negative values
	limit.high = (uint64_t)1 << 63;
	if ( negative ? limit.less( digits ) : !digits.less( limit ) )
		return outOfRange;
	if ( negative )
		digits.negate();

	value.low = digits.low;
	value.high = (SQLBIGINT)digits.high;
	value.scale = (SQLSMALLINT)( exponent < 0 ? -exponent : 0 );
	return NULL;
}

static const char * writeInt128( const SQL_FB_INT128_STRUCT & value, std::string & text )
{
	if ( value.scale < 0 || value.scale > maxInt128Scale )
		return outOfRange;

	Unsigned128 digits;
	digits.high = (uint64_t)value.high;
	digits.low = value.low;
	const bool negative = value.high < 0;
	if ( negative )
		digits.negate();

	text = digits.toText();
	if ( value.scale )
	{
		if ( text.size() <= (size_t)value.scale )
			text.insert( 0, value.scale + 1 - text.size(), '0' );
		text.insert( text.size() - value.scale, 1, '.' );
	}
	if ( negative )
		text.insert( 0, 1, '-' );
	return NULL;
}

static const size_t maxDecfloatDigits = 34;

static const char * readDecfloat( const std::string & text, SQL_FB_DECFLOAT_STRUCT & value )
{
	memset( &value, 0, sizeof( value ) );

	const size_t start = !text.empty() && ( text[0] == '-' || text[0] == '+' ) ? 1 : 0;
	if ( sameWord( text, start, "infinity" ) || sameWord( text, start, "inf" ) )
		value.kind = SQL_FB_DECFLOAT_INFINITY;
	else if ( sameWord( text, start, "nan" ) )
		value.kind = SQL_FB_DECFLOAT_NAN;
	else if ( sameWord( text, start, "snan" ) )
		value.kind = SQL_FB_DECFLOAT_SNAN;

	if ( value.kind != SQL_FB_DECFLOAT_FINITE )
	{
		value.sign = text[0] == '-';
		return NULL;
	}

	bool negative;
	int exponent;
	Unsigned128 digits;
	if ( const char * state = readNumber( text, negative, digits, exponent ) )
		return state;

	value.low = digits.low;
	value.high = digits.high;
	value.exponent = exponent;
	value.sign = negative;
	return NULL;
}

static const char * writeDecfloat( const SQL_FB_DECFLOAT_STRUCT & value, std::string & text )
{
	if ( value.sign != 0 && value.sign != 1 )
		return outOfRange;

	switch ( value.kind )
	{
	case SQL_FB_DECFLOAT_FINITE:
		{
			Unsigned128 digits;
			digits.high = value.high;
			digits.low = value.low;
			text = digits.toText();
			if ( text.size() > maxDecfloatDigits || value.exponent < -6176 || value.exponent > 6144 )
				return outOfRange;
			if ( value.exponent )
				text += "E" + std::to_string( value.exponent );
		}
		break;
	case SQL_FB_DECFLOAT_INFINITY:
		text = "Infinity";
		break;
	case SQL_FB_DECFLOAT_NAN:
		text = "NaN";
		break;
	case SQL_FB_DECFLOAT_SNAN:
		text = "sNaN";
		break;
	default:
		return outOfRange;
	}
	if ( value.sign )
		text.insert( 0, 1, '-' );
	return NULL;
}

// Reads digits and what follows them, one part of a date or a time
static bool readPart( const std::string & text, size_t & n, unsigned digits, char after, unsigned & value )
{
	value = 0;
	for ( unsigned count = 0; count < digits; ++count, ++n )
	{
		if ( n == text.size() || !isDigit( text[n] ) )
			return false;
		value = value * 10 + text[n] - '0';
	}
	if ( after && ( n == text.size() || text[n++] != after ) )
		return false;
	return true;
}

// Both structures name these fields the same
template <typename T>
static const char * readTimeAndZone( const std::string & text, size_t n, T & value )
{
	unsigned hour, minute, second;
	if ( !readPart( text, n, 2, ':', hour ) || !readPart( text, n, 2, ':', minute ) || !readPart( text, n, 2, 0, second ) )
		return invalidDateTime;

	unsigned fraction = 0;
	if ( n < text.size() && text[n] == '.' )
	{
		unsigned unit = 1000000000;
		for ( ++n; n < text.size() && isDigit( text[n] ) && unit > 1; ++n )
			fraction += ( text[n] - '0' ) * ( unit /= 10 );
	}

	// Without a zone it is a text of another type
	if ( n == text.size() || text[n++] != ' ' || n == text.size() || text.size() - n >= SQL_FB_TIME_ZONE_SIZE )
		return invalidDateTime;

	value.hour = (SQLUSMALLINT)hour;
	value.minute = (SQLUSMALLINT)minute;
	value.second = (SQLUSMALLINT)second;
	value.fraction = fraction;
	memcpy( value.timezone, text.c_str() + n, text.size() - n + 1 );
	return NULL;
}

template <typename T>
static const char * writeTimeAndZone( const T & value, std::string & text )
{
	if ( value.hour > 23 || value.minute > 59 || value.second > 59 || value.fraction > 999999999 )
		return invalidDateTime;

	const unsigned unit = 100000;	// Firebird stores ten-thousandths of a second
	if ( value.fraction % unit )
		return lostDigits;

	const void * end = memchr( value.timezone, 0, sizeof( value.timezone ) );
	const size_t length = end ? (const SQLCHAR*)end - value.timezone : 0;
	if ( !length )
		return invalidDateTime;
	for ( size_t n = 0; n < length; ++n )
	{
		const char c = (char)value.timezone[n];
		if ( !isDigit( c ) && !( c >= 'A' && c <= 'Z' ) && !( c >= 'a' && c <= 'z' ) && !strchr( "/_+-:", c ) )
			return invalidDateTime;
	}

	char time[40];
	snprintf( time, sizeof( time ), "%02u:%02u:%02u.%04u ", (unsigned)value.hour, (unsigned)value.minute,
		(unsigned)value.second, (unsigned)value.fraction / unit );
	text += time;
	text.append( (const char*)value.timezone, length );
	return NULL;
}

static const char * readTimestamp( const std::string & text, SQL_FB_TIMESTAMP_TZ_STRUCT & value )
{
	size_t n = 0;
	unsigned year, month, day;
	if ( !readPart( text, n, 4, '-', year ) || !readPart( text, n, 2, '-', month ) || !readPart( text, n, 2, ' ', day ) )
		return invalidDateTime;
	if ( const char * state = readTimeAndZone( text, n, value ) )
		return state;
	value.year = (SQLSMALLINT)year;
	value.month = (SQLUSMALLINT)month;
	value.day = (SQLUSMALLINT)day;
	return NULL;
}

static const char * writeTimestamp( const SQL_FB_TIMESTAMP_TZ_STRUCT & value, std::string & text )
{
	// The server checks if the month has this day
	if ( value.year < 1 || value.year > 9999 || value.month < 1 || value.month > 12 || value.day < 1 || value.day > 31 )
		return invalidDateTime;

	char date[40];
	snprintf( date, sizeof( date ), "%04d-%02u-%02u ", (int)value.year, (unsigned)value.month, (unsigned)value.day );
	text = date;
	return writeTimeAndZone( value, text );
}

int getFirebirdTypeSize( int cType )
{
	switch ( cType )
	{
	case SQL_C_FB_INT128:
		return sizeof( SQL_FB_INT128_STRUCT );
	case SQL_C_FB_DECFLOAT:
		return sizeof( SQL_FB_DECFLOAT_STRUCT );
	case SQL_C_FB_TIME_TZ:
		return sizeof( SQL_FB_TIME_TZ_STRUCT );
	case SQL_C_FB_TIMESTAMP_TZ:
		return sizeof( SQL_FB_TIMESTAMP_TZ_STRUCT );
	}
	return 0;
}

// Writes the value only if the whole text is valid
template <typename T>
static const char * readValue( const char * (*read)( const std::string &, T & ), const std::string & text, void * value )
{
	T result;
	memset( &result, 0, sizeof( result ) );
	const char * state = read( text, result );
	if ( !state )
		memcpy( value, &result, sizeof( result ) );
	return state;
}

const char * textToFirebirdType( int cType, const char * text, int length, void * value )
{
	while ( length > 0 && text[length - 1] == ' ' )
		--length;
	while ( length > 0 && *text == ' ' )
		++text, --length;

	const std::string trimmed( text, length > 0 ? length : 0 );
	switch ( cType )
	{
	case SQL_C_FB_INT128:
		return readValue( readInt128, trimmed, value );
	case SQL_C_FB_DECFLOAT:
		return readValue( readDecfloat, trimmed, value );
	case SQL_C_FB_TIME_TZ:
		return readValue<SQL_FB_TIME_TZ_STRUCT>(
			[]( const std::string & from, SQL_FB_TIME_TZ_STRUCT & to ) { return readTimeAndZone( from, 0, to ); }, trimmed, value );
	case SQL_C_FB_TIMESTAMP_TZ:
		return readValue( readTimestamp, trimmed, value );
	}
	return "HY003";
}

const char * firebirdTypeToText( int cType, const void * value, std::string & text )
{
	text.clear();
	switch ( cType )
	{
	case SQL_C_FB_INT128:
		return writeInt128( *(const SQL_FB_INT128_STRUCT*)value, text );
	case SQL_C_FB_DECFLOAT:
		return writeDecfloat( *(const SQL_FB_DECFLOAT_STRUCT*)value, text );
	case SQL_C_FB_TIME_TZ:
		return writeTimeAndZone( *(const SQL_FB_TIME_TZ_STRUCT*)value, text );
	case SQL_C_FB_TIMESTAMP_TZ:
		return writeTimestamp( *(const SQL_FB_TIMESTAMP_TZ_STRUCT*)value, text );
	}
	return "HY003";
}

}; // end namespace OdbcJdbcLibrary
