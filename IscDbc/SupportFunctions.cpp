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
 *  Copyright (c) 2003 Vladimir Tsvigun
 *  All Rights Reserved.
 */

// SupportFunctions.cpp: implementation of the SupportFunctions class.
//
//////////////////////////////////////////////////////////////////////

#ifdef _WINDOWS
#include <windows.h>
#endif
#include <time.h>
#include <string.h>
#include <sql.h>
#include <sqlext.h>
#include "Mlist.h"
#include "SupportFunctions.h"

#include <cstring>
#include <sstream>

namespace IscDbcLibrary {

#define ADD_SUPPORT_FN( typeFn, key, nameSql, nameFb, translateFn )																	\
	fn.set( SupportFunctions::typeFn, key, nameSql, sizeof(nameSql)-1, nameFb, sizeof(nameFb)-1, &SupportFunctions::translateFn );	\
	if ( j = listSupportFunctions.SearchAndInsert( &fn ), j < 0 )																	\
		listSupportFunctions[~j] = fn																								\

SupportFunctions supportFn;

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

SupportFunctions::SupportFunctions()
{
	CSupportFunction fn;
	int j;
	supportFn = NULL;

//  String functions

    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_BIT_LENGTH, 		"BIT_LENGTH", 		"BIT_LENGTH",		defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_CHAR_LENGTH, 	"CHAR_LENGTH", 		"CHAR_LENGTH",		defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_CHARACTER_LENGTH,"CHARACTER_LENGTH", "CHARACTER_LENGTH",	defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_OCTET_LENGTH, 	"OCTET_LENGTH", 	"OCTET_LENGTH",		defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_POSITION, 		"POSITION", 		"POSITION",			defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_ASCII, 			"ASCII", 			"ASCII_VAL",		defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_CHAR, 			"CHAR", 			"ASCII_CHAR",		defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_CONCAT, 			"CONCAT", 			"||",				concatTranslator );
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_DIFFERENCE, 		"DIFFERENCE", 		"NOT_IMPLEMENTED",	defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_INSERT, 			"INSERT", 			"OVERLAY",			insertTranslator );
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_LCASE, 			"LCASE", 			"LOWER",			defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_LEFT, 			"LEFT", 			"LEFT",				defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_LENGTH, 			"LENGTH", 			"CHAR_LENGTH(TRIM(TRAILING FROM ",	wrappedArgumentTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_LOCATE, 			"LOCATE", 			"POSITION",			defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_LOCATE_2, 		"LOCATE_2", 		"LOCATE_2",			defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_LTRIM, 			"LTRIM", 			"TRIM",				trimTranslator   );
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_REPEAT, 			"REPEAT", 			"NOT_IMPLEMENTED",	defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_REPLACE, 		"REPLACE", 			"REPLACE",			defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_RIGHT, 			"RIGHT", 			"RIGHT",			defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_RTRIM, 			"RTRIM", 			"TRIM",				trimTranslator   );
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_SOUNDEX, 		"SOUNDEX", 			"NOT_IMPLEMENTED",	defaultTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_SPACE, 			"SPACE", 			"RPAD",				spaceTranslator  );
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_SUBSTRING, 		"SUBSTRING", 		"SUBSTRING",		substringTranslator);
    ADD_SUPPORT_FN( STR_FN, SQL_FN_STR_UCASE, 			"UCASE", 			"UPPER",			defaultTranslator);

//  Numeric functions

	ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_ABS, 		"ABS", 		"ABS",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_ACOS, 		"ACOS", 	"ACOS",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_ASIN, 		"ASIN", 	"ASIN",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_ATAN, 		"ATAN",		"ATAN",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_ATAN2, 		"ATAN2", 	"ATAN2",	defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_CEILING,		"CEILING",	"CEILING",	defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_COS,			"COS",		"COS",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_COT, 		"COT", 		"COT",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_DEGREES, 	"DEGREES", 	"DEGREES",	defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_EXP, 		"EXP", 		"EXP",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_FLOOR, 		"FLOOR", 	"FLOOR",	defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_LOG, 		"LOG", 		"LN",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_LOG10, 		"LOG10", 	"LOG10",	defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_MOD, 		"MOD", 		"MOD",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_PI, 			"PI", 		"PI",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_POWER, 		"POWER", 	"POWER",	defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_RADIANS, 	"RADIANS", 	"RADIANS",	defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_RAND, 		"RAND", 	"RAND",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_ROUND, 		"ROUND", 	"ROUND",	defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_SIGN, 		"SIGN", 	"SIGN",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_SIN, 		"SIN", 		"SIN",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_SQRT, 		"SQRT", 	"SQRT",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_TAN, 		"TAN", 		"TAN",		defaultTranslator);
    ADD_SUPPORT_FN( NUM_FN, SQL_FN_NUM_TRUNCATE,	"TRUNCATE", "TRUNCATE", defaultTranslator);

//	Time and Date functions

    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_CURRENT_DATE, 		"CURRENT_DATE", 	" CURRENT_DATE ",			fullreplaceTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_CURRENT_TIME, 		"CURRENT_TIME", 	" CURRENT_TIME ",			fullreplaceTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_CURRENT_TIMESTAMP, "CURRENT_TIMESTAMP"," CURRENT_TIMESTAMP ",		fullreplaceTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_CURDATE, 			"CURDATE", 			" cast('now' as date)",		fullreplaceTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_CURTIME, 			"CURTIME", 			" cast('now' as time)",		fullreplaceTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_DAYNAME, 			"DAYNAME", 			"DAYNAME",				defaultTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_DAYOFMONTH, 		"DAYOFMONTH", 		" extract(day from ",		bracketfromTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_DAYOFWEEK, 		"DAYOFWEEK", 		"(1 + EXTRACT(WEEKDAY FROM ",	wrappedArgumentTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_DAYOFYEAR, 		"DAYOFYEAR", 		"(1 + EXTRACT(YEARDAY FROM ",	wrappedArgumentTranslator);
//  ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_EXTRACT, 			"EXTRACT", 			"EXTRACT",				defaultTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_HOUR, 				"HOUR", 			" extract(hour from ",		bracketfromTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_MINUTE, 			"MINUTE", 			" extract(minute from ",	bracketfromTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_MONTH, 			"MONTH", 			" extract(month from ",		bracketfromTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_MONTHNAME, 		"MONTHNAME", 		"MONTHNAME",			defaultTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_NOW, 				"NOW", 				" cast('now' as timestamp)",fullreplaceTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_QUARTER,			"QUARTER",			"QUARTER",				defaultTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_SECOND, 			"SECOND", 			" extract(second from ",	bracketfromTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_TIMESTAMPADD, 		"TIMESTAMPADD", 	"TIMESTAMPADD",			defaultTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_TIMESTAMPDIFF, 	"TIMESTAMPDIFF", 	"TIMESTAMPDIFF",		defaultTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_WEEK, 				"WEEK", 			"WEEK",					defaultTranslator);
    ADD_SUPPORT_FN( TD_FN, SQL_FN_TD_YEAR, 				"YEAR", 			" extract(year from ",		bracketfromTranslator);

//  System functions

    ADD_SUPPORT_FN( SYS_FN, SQL_FN_SYS_DBNAME, 			"DATABASE", 		"RDB$GET_CONTEXT('SYSTEM', 'DB_NAME')",	fullreplaceTranslator);
    ADD_SUPPORT_FN( SYS_FN, SQL_FN_SYS_DBNAME, 			"DBNAME", 			"DBNAME",			defaultTranslator);
    ADD_SUPPORT_FN( SYS_FN, SQL_FN_SYS_IFNULL, 			"IFNULL", 			"COALESCE",			defaultTranslator);
    ADD_SUPPORT_FN( SYS_FN, SQL_FN_SYS_USERNAME, 		"USER", 			"CURRENT_USER",		fullreplaceTranslator);

//  Convert functions

    ADD_SUPPORT_FN( CVT_FN, SQL_FN_CVT_CONVERT, 		"CONVERT", 			"CONVERT",			convertTranslator);
}

void SupportFunctions::translateNativeFunction ( char *&ptIn, char *&ptOut )
{
	CSupportFunction fn;

	while( *ptIn == ' ' )ptIn++;

	fn.nameSqlFn = ptIn;
	char * end = ptIn;

	while( *end && *end != ' ' && *end != '(' )end++;
	fn.lenSqlFn = (int)( end - ptIn );

	if ( fn.lenSqlFn )
	{
		int ret = listSupportFunctions.Search( &fn );
		if( ret != -1 )
		{
			supportFn = &listSupportFunctions[ ret ];
			(this->*supportFn->translate)( ptIn, ptOut );
		}
	}
}

// LENGTH, DAYOFWEEK and DAYOFYEAR wrap one expression in two pairs of parentheses.
void SupportFunctions::wrappedArgumentTranslator ( char *&ptIn, char *&ptOut )
{
	char *end = ptIn;
	std::vector<std::string> args;

	if ( !Tokenize ( end, args ) || args.size() != 1 )
		return;

	const std::string result = std::string ( supportFn->nameFbFn ) + args.front() + "))";
	lenSqlFn = (int)( end + 1 - ptOut );
	lenFbFn = (int)result.size();
	lenOut = (int)strlen ( ptOut );
	writeResult ( result.c_str(), ptOut );
	ptIn = ptOut;
}

void SupportFunctions::defaultTranslator ( char *&ptIn, char *&ptOut )
{
	int offset = (int)( ptIn - ptOut );
	lenOut = (int)strlen ( ptOut );
	lenSqlFn = supportFn->lenSqlFn;
	lenFbFn = supportFn->lenFbFn;

	lenSqlFn += offset;
	writeResult ( supportFn->nameFbFn, ptOut );
	ptIn = ptOut;
}

void SupportFunctions::fullreplaceTranslator ( char *&ptIn, char *&ptOut )
{
	lenFbFn = supportFn->lenFbFn;
	lenOut = (int)strlen ( ptOut );

	while( *ptIn && *ptIn != ')' && *ptIn != '}' )ptIn++;

	if( *ptIn != ')' && *ptIn != '}' )
		return;

	lenSqlFn = (int)( ptIn - ptOut );

	if( *ptIn == ')' )
		lenSqlFn++;

	writeResult ( supportFn->nameFbFn, ptOut );
	ptIn = ptOut;
}

// translate {fn CONVERT(value,SQL_INTEGER) }
// to cast(value as integer)
void SupportFunctions::convertTranslator ( char *&ptIn, char *&ptOut )
{
	lenFbFn = supportFn->lenFbFn;
	lenOut = (int)strlen ( ptOut );
	char * paramSqlType, * paramValue, * end;
	int lenSqlType, lenValue;
	const char * type = NULL;

	paramValue = ptIn + supportFn->lenSqlFn;

	while( *paramValue && *paramValue != '(' )
		paramValue++;

	if ( *paramValue != '(' )
		return;

	paramValue++; // '('

	while( *paramValue == ' ' )
		paramValue++;

	end = paramValue;

	while( *end && *end != ',' ) end++;

	if ( *end != ',' )
		return;

	lenValue = (int)( end - paramValue );
	end++; // ','

	paramSqlType = end;

	while( *paramSqlType == ' ' )
		paramSqlType++;

	end = paramSqlType;

	while ( *end && *end!=' ' && *end!=')' ) end++;

	lenSqlType = (int)( end - paramSqlType );

	switch ( lenSqlType )
	{
	case 7:
		if ( !strncasecmp ( paramSqlType, "SQL_BIT", lenSqlType) )
			type = "char character set octets";
		break;
	case 8:
		if ( !strncasecmp ( paramSqlType, "SQL_CHAR", lenSqlType) )
			type = "char";
		else if ( !strncasecmp ( paramSqlType, "SQL_REAL", lenSqlType) )
			type = "float";
		else if ( !strncasecmp ( paramSqlType, "SQL_DATE", lenSqlType) )
			type = "date";
		break;
	case 9:
		if ( !strncasecmp ( paramSqlType, "SQL_FLOAT", lenSqlType) )
			type = "double precision";
		break;
	case 10:
		if ( !strncasecmp ( paramSqlType, "SQL_BIGINT", lenSqlType) )
			type = "bigint";
		else if ( !strncasecmp ( paramSqlType, "SQL_DOUBLE", lenSqlType) )
			type = "double precision";
		else if ( !strncasecmp ( paramSqlType, "SQL_BINARY", lenSqlType) )
			type = "blob";
		break;
	case 11:
		if ( !strncasecmp ( paramSqlType, "SQL_INTEGER", lenSqlType) )
			type = "integer";
		else if ( !strncasecmp ( paramSqlType, "SQL_VARCHAR", lenSqlType) )
			type = "varchar";
		else if ( !strncasecmp ( paramSqlType, "SQL_DECIMAL", lenSqlType) )
			type = "bigint";
		else if ( !strncasecmp ( paramSqlType, "SQL_NUMERIC", lenSqlType) )
			type = "bigint";
		else if ( !strncasecmp ( paramSqlType, "SQL_TINYINT", lenSqlType) )
			type = "char character set octets";
		break;
	case 12:
		if ( !strncasecmp ( paramSqlType, "SQL_SMALLINT", lenSqlType) )
			type = "smallint";
		break;
	case 13:
		if ( !strncasecmp ( paramSqlType, "SQL_VARBINARY", lenSqlType) )
			type = "blob";
		else if ( !strncasecmp ( paramSqlType, "SQL_TYPE_DATE", lenSqlType) )
			type = "date";
		else if ( !strncasecmp ( paramSqlType, "SQL_TYPE_TIME", lenSqlType) )
			type = "time";
		else if ( !strncasecmp ( paramSqlType, "SQL_TIMESTAMP", lenSqlType) )
			type = "timestamp";
		break;
	case 15:
		if ( !strncasecmp ( paramSqlType, "SQL_LONGVARCHAR", lenSqlType) )
			type = "blob sub_type 1";
		break;
//	case 16:
//		if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_DAY", lenSqlType) )
//			type = "interval sub_type 3";
//		break;
	case 17:
		if ( !strncasecmp ( paramSqlType, "SQL_LONGVARBINARY", lenSqlType) )
			type = "blob";
//		else if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_YEAR", lenSqlType) )
//			type = "interval sub_type 1";
//		else if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_HOUR", lenSqlType) )
//			type = "interval sub_type 4";
		break;
	case 18:
		if ( !strncasecmp ( paramSqlType, "SQL_TYPE_TIMESTAMP", lenSqlType) )
			type = "timestamp";
//		else if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_MONTH", lenSqlType) )
//			type = "interval sub_type 2";
		break;
//	case 19:
//		if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_MINUTE", lenSqlType) )
//			type = "interval sub_type 5";
//		else if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_SECOND", lenSqlType) )
//			type = "interval sub_type 6";
//		break;
//	case 24:
//		if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_DAY_TO_HOUR", lenSqlType) )
//			type = "interval sub_type 8";
//		break;
//	case 26:
//		if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_YEAR_TO_MONTH", lenSqlType) )
//			type = "interval sub_type 3";
//		else if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_DAY_TO_MINUTE", lenSqlType) )
//			type = "interval sub_type 9";
//		else if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_DAY_TO_SECOND", lenSqlType) )
//			type = "interval sub_type 10";
//		break;
//	case 27:
//		if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_HOUR_TO_MINUTE", lenSqlType) )
//			type = "interval sub_type 11";
//		else if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_HOUR_TO_SECOND", lenSqlType) )
//			type = "interval sub_type 12";
//		break;
//	case 28:
//		if ( !strncasecmp ( paramSqlType, "SQL_INTERVAL_MINUTE_TO_SECOND", lenSqlType) )
//			type = "interval sub_type 13";
//		break;
	default:
		return;
	}

	if ( !type )
		return;

	while( *end && *end != ')' ) end++;

	if ( *end != ')' )
		return;

	end++; // ')'

	memcpy( ptOut, " cast(", 6 ); ptOut += 6 ;
	memmove( ptOut, paramValue, lenValue ); ptOut += lenValue ;
	lenOut = (int)strlen ( ptOut );

	lenSqlFn = (int)( end - ptOut );
// allSize : ' as ' : lentype : ') '
//             4   + lentype +  2
	lenSqlType = (int)strlen(type);
	lenFbFn = 6 + lenSqlType;

	if ( lenSqlFn > lenFbFn )
		memmove ( ptOut, ptOut + lenSqlFn - lenFbFn, lenOut + lenFbFn - lenSqlFn + 1 );
	else if ( lenSqlFn < lenFbFn )
		memmove ( ptOut - lenSqlFn + lenFbFn, ptOut, lenOut + 1 );

	memcpy( ptOut, " as ", 4 ); ptOut += 4 ;
	memcpy( ptOut, type, lenSqlType ); ptOut += lenSqlType ;
	memcpy( ptOut, ") ", 2 ); ptOut += 2 ;
	ptIn = ptOut;
}

void SupportFunctions::bracketfromTranslator ( char *&ptIn, char *&ptOut )
{
	lenFbFn = supportFn->lenFbFn;
	lenOut = (int)strlen ( ptOut );

	while( *ptIn && *ptIn != '(' )ptIn++;

	if( *ptIn != '(' )
		return;

	ptIn++; // '('
	lenSqlFn = (int)( ptIn - ptOut );

	writeResult ( supportFn->nameFbFn, ptOut );
	ptIn = ptOut;
}
/*
* Tokenize string (param1, param2,...,paramN) to a vector of tokens [param1,...,paramN]
* ptIn finally points to the trailing ')' of our expression - or to 0-char, if the bracket is not found
* 
* Returns true on success & false on error
*/
bool SupportFunctions::Tokenize(char*& ptIn, std::vector<std::string>& vtokens)
{
	char* pBegin = std::strchr(ptIn, '(');
	if (!pBegin) return false;

	auto bracketCounter = 0;
	char quote = 0; // the open quote: ' of a string or " of an identifier
	char* ptr = pBegin;

	for (char* pToken = ptr + 1; *ptr; ++ptr)
	{
		if (quote)
		{
			if (*ptr == quote) quote = 0;
		}
		else if (*ptr == '\'' || *ptr == '"')
			quote = *ptr;
		else
		{
			bracketCounter += *ptr == '(';
			bracketCounter -= *ptr == ')';

			if ((bracketCounter == 1 && *ptr == ',') || !bracketCounter)
			{
				vtokens.emplace_back(pToken, ptr - pToken);
				pToken = ptr + 1;
				if (!bracketCounter) break;
			}
		}
	}
	if (!*ptr) return false;
	if (bracketCounter || quote) return false;

	ptIn = ptr;
	return true;
}

// translate {fn SUBSTRING(value,from,for) }
// to SUBSTRING(value FROM from FOR for)
void SupportFunctions::substringTranslator(char*& ptIn, char*& ptOut)
{
	char* pEnd = ptIn;
	std::vector<std::string> vtokens;

	if (!Tokenize(pEnd, vtokens)) return;
	if (vtokens.size() != 2 && vtokens.size() != 3) return;

	std::ostringstream oss;
	oss << std::string(supportFn->nameFbFn, supportFn->lenFbFn);
	oss << "(";
	oss << vtokens.at(0);
	oss << " FROM " << vtokens.at(1);
	if (vtokens.size() == 3) oss << " FOR " << vtokens.at(2);
	oss << ")";

	const size_t offset = ptIn - ptOut;

	lenSqlFn = offset + pEnd - ptIn + 1;
	lenFbFn = oss.str().size();
	lenOut = (int)strlen(ptOut);

	writeResult(oss.str().c_str(), ptOut);
	ptIn = ptOut;
}

void SupportFunctions::concatTranslator(char*& ptIn, char*& ptOut)
{
	char* pEnd = ptIn;
	std::vector<std::string> vtokens;

	if (!Tokenize(pEnd, vtokens)) return;
	if (vtokens.size() != 2) return;

	std::ostringstream oss;
	oss << vtokens.at(0) << std::string(supportFn->nameFbFn, supportFn->lenFbFn) << vtokens.at(1);

	const size_t offset = ptIn - ptOut;

	lenSqlFn = offset + pEnd - ptIn + 1;
	lenFbFn = oss.str().size();
	lenOut = (int)strlen(ptOut);

	writeResult(oss.str().c_str(), ptOut);
	ptIn = ptOut;
}

void SupportFunctions::insertTranslator(char*& ptIn, char*& ptOut)
{
	char* pEnd = ptIn;
	std::vector<std::string> vtokens;

	if (!Tokenize(pEnd, vtokens)) return;
	if (vtokens.size() != 4) return;

	std::ostringstream oss;
	oss << std::string(supportFn->nameFbFn, supportFn->lenFbFn);
	oss << "(";
	oss << vtokens.at(0);
	oss << " PLACING " << vtokens.at(3);
	oss << " FROM " << vtokens.at(1);
	oss << " FOR " << vtokens.at(2);
	oss << ")";

	const size_t offset = ptIn - ptOut;

	lenSqlFn = offset + pEnd - ptIn + 1;
	lenFbFn = oss.str().size();
	lenOut = (int)strlen(ptOut);

	writeResult(oss.str().c_str(), ptOut);
	ptIn = ptOut;
}

void SupportFunctions::trimTranslator(char*& ptIn, char*& ptOut)
{
	char* pEnd = ptIn;
	std::vector<std::string> vtokens;

	if (!Tokenize(pEnd, vtokens)) return;
	if (vtokens.size() != 1) return;

	std::ostringstream oss;
	oss << std::string(supportFn->nameFbFn, supportFn->lenFbFn);
	oss << "(";
	oss << ( *supportFn->nameSqlFn == 'L' ? "LEADING" : "TRAILING");
	oss << " FROM ";
	oss << vtokens.at(0);
	oss << ")";

	const size_t offset = ptIn - ptOut;

	lenSqlFn = offset + pEnd - ptIn + 1;
	lenFbFn = oss.str().size();
	lenOut = (int)strlen(ptOut);

	writeResult(oss.str().c_str(), ptOut);
	ptIn = ptOut;
}

void SupportFunctions::spaceTranslator(char*& ptIn, char*& ptOut)
{
	char* pEnd = ptIn;
	std::vector<std::string> vtokens;

	if (!Tokenize(pEnd, vtokens)) return;
	if (vtokens.size() != 1) return;

	std::ostringstream oss;
	oss << std::string(supportFn->nameFbFn, supportFn->lenFbFn);
	oss << "(";
	oss << "'', " << vtokens.at(0);
	oss << ")";

	const size_t offset = ptIn - ptOut;

	lenSqlFn = offset + pEnd - ptIn + 1;
	lenFbFn = oss.str().size();
	lenOut = (int)strlen(ptOut);

	writeResult(oss.str().c_str(), ptOut);
	ptIn = ptOut;
}

}; // end namespace IscDbcLibrary
