// InfoReader.h: walks over the answer of a getInfo() call.
//
//////////////////////////////////////////////////////////////////////

#if !defined(_INFOREADER_H_)
#define _INFOREADER_H_

namespace IscDbcLibrary {

// An answer is a list of items: a code, a length in two bytes and the data.
// An item that does not fit in the buffer ends the list.
class InfoReader
{
public:
	InfoReader( const char *buffer, int size ) : position( buffer ), end( buffer + size ) {}

	bool next()
	{
		if ( end - position < 3 || *position == isc_info_end || *position == isc_info_truncated )
			return false;

		item = *position;
		length = (unsigned char)position[1] | (unsigned char)position[2] << 8;
		data = position + 3;
		if ( length > end - data )
			return false;

		position = data + length;
		return true;
	}

	int number() const
	{
		unsigned value = 0;
		for ( int i = 0; i < length && i < (int)sizeof( value ); ++i )
			value |= (unsigned)(unsigned char)data[i] << ( 8 * i );
		return (int)value;
	}

	char		item = 0;
	int			length = 0;
	const char	*data = nullptr;

private:
	const char	*position;
	const char	*end;
};

}; // end namespace IscDbcLibrary

#endif // !defined(_INFOREADER_H_)
