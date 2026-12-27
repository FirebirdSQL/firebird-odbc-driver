/*
 *  
 *     The contents of this file are subject to the Initial 
 *     Developer's Public License Version 1.0 (the "License"); 
 *     you may not use this file except in compliance with the 
 *     License. You may obtain a copy of the License at 
 *     http://www.ibphoenix.com/main.nfs?a=ibphoenix&page=ibp_idpl.
 *
 *     Software distributed under the License is distributed on 
 *     an "AS IS" basis, WITHOUT WARRANTY OF ANY KIND, either 
 *     express or implied.  See the License for the specific 
 *     language governing rights and limitations under the License.
 *
 *
 *  The Original Code was created by Vladimir Tsvigun for IBPhoenix.
 *
 *  Copyright (c) 2005 Vladimir Tsvigun
 *  All Rights Reserved.
 */

// MultibyteConvert.cpp: implementation of the MultibyteConvert class.
//
//////////////////////////////////////////////////////////////////////

#ifdef _WINDOWS
#include <windows.h>
#else
#include <wchar.h>
#endif
#include <time.h>
#include <string.h>
#include "IscDbc.h"
#include "Mlist.h"

#define CODE_CHARSETS(name,code,size)	{#name,sizeof(#name)-1,code,size},

namespace IscDbcLibrary {

struct IntlCharsets
{
	const char	*name;
	short	lengthName;
	short	code;
	short	size;

} const listCharsets[] = {

	CODE_CHARSETS( NONE			,  0, 1 )
	CODE_CHARSETS( OCTETS		,  1, 1 )
	CODE_CHARSETS( ASCII		,  2, 1 )
	CODE_CHARSETS( UNICODE_FSS	,  3, 3 )
	CODE_CHARSETS( UTF8			,  4, 4 )
	CODE_CHARSETS( SJIS_0208	,  5, 2 )
	CODE_CHARSETS( EUCJ_0208	,  6, 2 )
	CODE_CHARSETS( JIS_0208		,  7, 2 )
	CODE_CHARSETS( UNICODE_UCS2	,  8, 3 )
	CODE_CHARSETS( DOS737		,  9, 1 )
	CODE_CHARSETS( DOS437		, 10, 1 )
	CODE_CHARSETS( DOS850		, 11, 1 )
	CODE_CHARSETS( DOS865		, 12, 1 )
	CODE_CHARSETS( DOS860		, 13, 1 )
	CODE_CHARSETS( DOS863		, 14, 1 )
	CODE_CHARSETS( DOS775		, 15, 1 )
	CODE_CHARSETS( DOS858		, 16, 1 )
	CODE_CHARSETS( DOS862		, 17, 1 )
	CODE_CHARSETS( DOS864		, 18, 1 )
	CODE_CHARSETS( NEXT			, 19, 1 )
	CODE_CHARSETS( NEXT			, 20, 1 )
	CODE_CHARSETS( ISO8859_1	, 21, 1 )
	CODE_CHARSETS( ISO8859_2	, 22, 1 )
	CODE_CHARSETS( ISO8859_3	, 23, 1 )
	CODE_CHARSETS( NEXT			, 24, 1 )
	CODE_CHARSETS( NEXT			, 25, 1 )
	CODE_CHARSETS( NEXT			, 26, 1 )
	CODE_CHARSETS( NEXT			, 27, 1 )
	CODE_CHARSETS( NEXT			, 28, 1 )
	CODE_CHARSETS( NEXT			, 29, 1 )
	CODE_CHARSETS( NEXT			, 30, 1 )
	CODE_CHARSETS( NEXT			, 31, 1 )
	CODE_CHARSETS( NEXT			, 32, 1 )
	CODE_CHARSETS( NEXT			, 33, 1 )
	CODE_CHARSETS( ISO8859_4	, 34, 1 )
	CODE_CHARSETS( ISO8859_5	, 35, 1 )
	CODE_CHARSETS( ISO8859_6	, 36, 1 )
	CODE_CHARSETS( ISO8859_7	, 37, 1 )
	CODE_CHARSETS( ISO8859_8	, 38, 1 )
	CODE_CHARSETS( ISO8859_9	, 39, 1 )
	CODE_CHARSETS( ISO8859_13	, 40, 1 )
	CODE_CHARSETS( NEXT			, 41, 1 )
	CODE_CHARSETS( NEXT			, 42, 1 )
	CODE_CHARSETS( NEXT			, 43, 1 )
	CODE_CHARSETS( KSC_5601		, 44, 2 )
	CODE_CHARSETS( DOS852		, 45, 1 )
	CODE_CHARSETS( DOS857		, 46, 1 )
	CODE_CHARSETS( DOS861		, 47, 1 )
	CODE_CHARSETS( DOS866		, 48, 1 )
	CODE_CHARSETS( DOS869		, 49, 1 )
	CODE_CHARSETS( CYRL			, 50, 1 )
	CODE_CHARSETS( WIN1250		, 51, 1 )
	CODE_CHARSETS( WIN1251		, 52, 1 )
	CODE_CHARSETS( WIN1252		, 53, 1 )
	CODE_CHARSETS( WIN1253		, 54, 1 )
	CODE_CHARSETS( WIN1254		, 55, 1 )
	CODE_CHARSETS( BIG_5		, 56, 2 )
	CODE_CHARSETS( GB_2312		, 57, 2 )
	CODE_CHARSETS( WIN1255		, 58, 1 )
	CODE_CHARSETS( WIN1256		, 59, 1 )
	CODE_CHARSETS( WIN1257		, 60, 1 )
	CODE_CHARSETS( NEXT			, 61, 1 )
	CODE_CHARSETS( NEXT			, 62, 1 )
	CODE_CHARSETS( KOI8R		, 63, 1 )
	CODE_CHARSETS( KOI8U		, 64, 1 )
	CODE_CHARSETS( WIN1258		, 65, 1 )
	CODE_CHARSETS( TIS620		, 66, 1 )
	CODE_CHARSETS( GBK			, 67, 2 )
	CODE_CHARSETS( CP943C		, 68, 2 )
	CODE_CHARSETS( GB18030		, 69, 4 )
};

#define SIZE_OF_LISTCHARSETS ( sizeof( listCharsets ) / sizeof( *listCharsets ) )

// ISO8859_1 is also the beginning of ISO8859_13
static bool isNameCharacter( char c )
{
	return ( c >= '0' && c <= '9' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' ) || c == '_';
}

int findCharsetsCode( const char *charset )
{
	const IntlCharsets *p = listCharsets;
	const IntlCharsets *end = listCharsets + SIZE_OF_LISTCHARSETS;

	while ( p < end )
	{
		if ( !strncasecmp( charset, p->name, p->lengthName ) && !isNameCharacter( charset[p->lengthName] ) )
		{
			return p->code;
		}
		++p;
	}

	return 0;
}

int getCharsetSize( int charsetCode )
{
	if ( charsetCode > 0 ) charsetCode &= 0xff;
	if ( charsetCode < 0 || charsetCode >= (int)SIZE_OF_LISTCHARSETS )
		return 1;
	return listCharsets[ charsetCode ].size;
}

}; // end namespace IscDbcLibrary
