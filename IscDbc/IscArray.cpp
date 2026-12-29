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

//  
// IscArray.cpp: IscArray class.
//
//////////////////////////////////////////////////////////////////////

#include "stdio.h"
#include <stdlib.h>
#include <ctype.h>
#include <limits.h>
#include <string>

#include "IscDbc.h"
#include "IscArray.h"
#include "Value.h"
#include "IscConnection.h"
#include "IscStatement.h"
#include "SQLError.h"

#define SET_INFO_FROM_SUBTYPE( a, b, c ) arrSubTypeElement == 1 ? (a) :  arrSubTypeElement == 2 ? (b) : (c)

using namespace Firebird;

namespace IscDbcLibrary {

extern char charTable [];

// NUMERIC and DECIMAL elements are integers with a scale: 1.25 in a
// NUMERIC(9,2) is 125, with decimals = 2.

static void appendScaled( std::string &text, long long value, int decimals )
{
	std::string digits = std::to_string( value );
	const size_t sign = value < 0 ? 1 : 0;

	if ( decimals > 0 )
	{
		if ( digits.size() - sign <= (size_t)decimals )
			digits.insert( sign, decimals + 1 - (digits.size() - sign), '0' );
		digits.insert( digits.size() - decimals, 1, '.' );
	}
	text += digits;
}

// Excess decimals are rounded half away from zero, as the server does.
// Like atoi(), this stops at the first character that is not part of a number.
static long long parseScaled( const char *text, int length, int decimals, long long maxValue )
{
	const char *end = text + length;
	std::string digits;
	long long point = -1;	// digits before the decimal point

	while ( text < end && isspace( (unsigned char)*text ) )
		++text;

	const bool negative = text < end && *text == '-';
	if ( text < end && ( *text == '-' || *text == '+' ) )
		++text;

	for ( ; text < end; ++text )
	{
		if ( isdigit( (unsigned char)*text ) )
			digits += *text;
		else if ( *text == '.' && point < 0 )
			point = digits.size();
		else
			break;
	}
	if ( point < 0 )
		point = digits.size();

	if ( !digits.empty() && text < end && ( *text == 'e' || *text == 'E' ) )
	{
		const bool negativeExponent = ++text < end && *text == '-';
		if ( text < end && ( *text == '-' || *text == '+' ) )
			++text;

		int exponent = 0;
		for ( ; text < end && isdigit( (unsigned char)*text ); ++text )
			if ( exponent < 100000000 )
				exponent = exponent * 10 + ( *text - '0' );
		point += negativeExponent ? -exponent : exponent;
	}

	const unsigned long long limit = (unsigned long long)maxValue + ( negative ? 1 : 0 );
	const long long wanted = point + decimals;	// digits of the scaled integer
	const size_t first = digits.find_first_not_of( '0' );
	unsigned long long value = 0;
	bool overflow = false;

	if ( first != std::string::npos )
	{
		for ( long long n = first; n < wanted && !overflow; ++n )
		{
			const unsigned digit = n < (long long)digits.size() ? digits[(size_t)n] - '0' : 0;
			overflow = value > ( limit - digit ) / 10;
			value = value * 10 + digit;
		}

		if ( !overflow && wanted >= 0 && wanted < (long long)digits.size() && digits[(size_t)wanted] >= '5' )
			overflow = ++value > limit;
	}

	if ( overflow )
		throw SQLEXCEPTION (CONVERSION_ERROR, "Numeric value out of range in an array element");

	return negative ? (long long)( 0 - value ) : (long long)value;
}

void CAttrArray::loadAttributes ( IscStatement *stmt, const char * nameRelation, const char * nameFields, int sqlsubtype )
{
	ISC_STATUS statusVector [20];
	IscConnection * connection = stmt->connection;
	isc_tr_handle transactionHandle = NULL;
	isc_db_handle dbHandle = NULL;

	if (!connection->GDS->_get_transaction_handle( statusVector, &transactionHandle, stmt->startTransaction() )
	        &&
	    !connection->GDS->_get_database_handle( statusVector, &dbHandle, connection->databaseHandle )
	        &&
	    !connection->GDS->_array_lookup_bounds(statusVector, &dbHandle, &transactionHandle,
						(char*)nameRelation, (char*)nameFields, &arrDesc) )
	{
		// Counted in 64 bits, and never past INT_MAX: see checkBufData()
		long long count = 1;
		for(int i = 0; i < arrDesc.array_desc_dimensions; i++)
		{
			count *= (long long)arrDesc.array_desc_bounds[i].array_bound_upper -
					arrDesc.array_desc_bounds[i].array_bound_lower + 1;
			if ( count > INT_MAX )
				count = INT_MAX;
		}
		arrCountElement = (int)count;

// Examples array long: 1,2,3,4 to string '{1,2,3,4}' octetLength = 45
//          array varchar(15): aa,sa,dsd,ww to string '{'aa','sa','dsd','ww'}' octetLength = 73
		long long octetLength = (count - 1)  // + (',' * (count elements - 1) )
						 + 2; // + ( '{','}' ) - size 2

		arrSizeElement = arrDesc.array_desc_length;
		arrTypeElement = arrDesc.array_desc_dtype;

		switch ( arrTypeElement )
		{
		case blr_varying:
		case blr_varying2:
			arrSizeElement += 2;
			octetLength += 2 * count; // + ''
			break;
		case blr_cstring:
		case blr_cstring2:
			arrSizeElement += 1;
			octetLength += 2 * count; // + ''
			break;
		case blr_text:
		case blr_text2:
			octetLength += 2 * count; // + ''
			break;
		}

		octetLength += getPrecisionInternal() * count;
		if ( getDecimals() )
			octetLength += 3 * count; // + '-', '.' and the zero in 0.01
		arrOctetLength = octetLength > INT_MAX ? INT_MAX : (int)octetLength;

		const long long dataSize = arrSizeElement * count;
		arrBufDataSize = dataSize > INT_MAX ? 0 : (int)dataSize;	// 0: too large for the API
		arrBufData = NULL;
		arrSubTypeElement = sqlsubtype;
	}
	else
	{
		memset( this, 0, sizeof ( *this) );
		THROW_ISC_EXCEPTION_LEGACY (connection, statusVector);
	}
}

int CAttrArray::getDecimals()
{
	const signed char scale = (signed char)arrDesc.array_desc_scale;	// a char, unsigned on ARM

	switch ( arrTypeElement )
	{
	case blr_short:
	case blr_long:
	case blr_int64:
		return scale < 0 ? -scale : 0;
	}

	return 0;
}

int CAttrArray::getPrecisionInternal()
{
	switch ( arrTypeElement )
	{
	case blr_short:
		return SET_INFO_FROM_SUBTYPE(	MAX_NUMERIC_SHORT_LENGTH,
										MAX_DECIMAL_SHORT_LENGTH,
										MAX_SMALLINT_LENGTH);

	case blr_long:
		return SET_INFO_FROM_SUBTYPE(	MAX_NUMERIC_LONG_LENGTH,
										MAX_DECIMAL_LONG_LENGTH,
										MAX_INT_LENGTH);

	case blr_float:
		return MAX_FLOAT_LENGTH;

	case blr_d_float:
	case blr_double:
		return SET_INFO_FROM_SUBTYPE(	MAX_NUMERIC_DOUBLE_LENGTH,
										MAX_DECIMAL_DOUBLE_LENGTH,
										MAX_DOUBLE_LENGTH);

	case blr_quad:
	case blr_int64:
		return SET_INFO_FROM_SUBTYPE(	MAX_NUMERIC_LENGTH,
										MAX_DECIMAL_LENGTH,
										MAX_QUAD_LENGTH);

	case blr_sql_time:
		return MAX_TIME_LENGTH;

	case blr_sql_date:
		return MAX_DATE_LENGTH;

	case blr_timestamp:
		return MAX_TIMESTAMP_LENGTH;
	}

	return arrDesc.array_desc_length;
}

int	CAttrArray::getBufferLength()
{
	return arrOctetLength;
//	return arrDesc.array_desc_length * arrCountElement;
}

JString CAttrArray::getFbSqlType()
{
	char temp [30];
	char name [80];
	const char * type = temp;
	signed char sqlscale = (signed char)arrDesc.array_desc_scale;
	unsigned short sqllen = arrDesc.array_desc_length;

	switch ( arrTypeElement )
	{
	case blr_bool:
		type = "BOOLEAN";
		break;

	case blr_short:
		if ( arrSubTypeElement == 1 )
			sprintf (temp, "NUMERIC(%d,%d)", MAX_NUMERIC_SHORT_LENGTH, -sqlscale);
		else if ( arrSubTypeElement == 2 )
			sprintf (temp, "DECIMAL(%d,%d)", MAX_DECIMAL_SHORT_LENGTH, -sqlscale);
		else
			type = "SMALLINT";
		break;

	case blr_long:
		if ( arrSubTypeElement == 1 )
			sprintf (temp, "NUMERIC(%d,%d)", MAX_NUMERIC_LONG_LENGTH, -sqlscale);
		else if ( arrSubTypeElement == 2 )
			sprintf (temp, "DECIMAL(%d,%d)", MAX_DECIMAL_LONG_LENGTH, -sqlscale);
		else
			type = "INTEGER";
		break;

	case blr_int64:
		if ( arrSubTypeElement == 1 )
			sprintf (temp, "NUMERIC(%d,%d)", MAX_NUMERIC_LENGTH, -sqlscale);
		else if ( arrSubTypeElement == 2 )
			sprintf (temp, "DECIMAL(%d,%d)", MAX_DECIMAL_LENGTH, -sqlscale);
		else
			type = "BIGINT";
		break;

	case blr_quad:
		type = "QUAD";
		break;

	case blr_timestamp:
		type = "TIMESTAMP";
		break;

	case blr_sql_time:
		type = "TIME";
		break;

	case blr_sql_date:
		type = "DATE";
		break;

	case blr_float:
		type = "FLOAT";
		break;

	case blr_d_float:
	case blr_double:
		if ( arrSubTypeElement == 1 )
			sprintf (temp, "NUMERIC(%d,%d)", MAX_NUMERIC_DOUBLE_LENGTH, -sqlscale);
		else if ( arrSubTypeElement == 2 )
			sprintf (temp, "DECIMAL(%d,%d)", MAX_DECIMAL_DOUBLE_LENGTH, -sqlscale);
		else
			type = "DOUBLE PRECISION";
		break;

	case blr_text:
	case blr_text2:
		if ( sqllen == 1 )
		{
			if ( arrSubTypeElement == 1 )
				type = "CHAR CHARACTER SET OCTETS";
			else
				type = "CHAR";
		}
		else
			sprintf (temp, "CHAR(%d)", sqllen);
		break;

	case blr_varying:
	case blr_varying2:
		sprintf (temp, "VARCHAR(%d)", sqllen);
		break;

	case blr_cstring:
	case blr_cstring2:
		sprintf (temp, "CSTRING(%d)", sqllen);
		break;

	default:
		type = "*unknown type*";
	}

	int len = sprintf (name, "%s[", type);
	char * ch = name + len;
	for(int i = 0; i < arrDesc.array_desc_dimensions; i++)
	{
		len = sprintf ( ch , "%d:%d,", arrDesc.array_desc_bounds[i].array_bound_lower
									, arrDesc.array_desc_bounds[i].array_bound_upper);
		ch += len;
	}
	*(ch-1) = ']';
	*ch = '\0';

	return name;
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

IscArray::IscArray()
{
	init();
}

IscArray::IscArray ( CAttrArray * ptArr )
{
	init();
	attach(ptArr);
}

IscArray::IscArray ( IscStatement *stmt, CAttrSqlVar * var )
{
	init();
	statement = stmt;
	bind(stmt, var);
}

IscArray::~IscArray()
{
	removeBufData();
}

void IscArray::init()
{
	enType = enTypeArray;

	statement = NULL;
	memset ( &arrayTempId, ~0, sizeof ( ISC_QUAD ) );
	arrayId = &arrayTempId;
	clearData = false;
	fetched = false;
	fetchedBinary = false;
	memset ( (CAttrArray *)this , 0, sizeof(*(CAttrArray *)this) );
}

void IscArray::attach(CAttrArray * arr, bool fetchBinary, bool bClear)
{
	memcpy ( (CAttrArray *)this, arr, sizeof(*(CAttrArray *)this) );
	fetchedBinary = fetchBinary;
	offset = 0;
	clearData = bClear;
}

void IscArray::attach(char * pointBlob, bool fetchBinary, bool bClear)
{
	clear();
	CAttrArray * arr = static_cast<CAttrArray*>(loadCursorPointer(pointBlob));
	attach(arr, fetchBinary, bClear);
	fetched = false;
}

void IscArray::detach(CAttrArray * arr)
{
	memcpy ( arr, (CAttrArray *)this, sizeof(*(CAttrArray *)this) );
	clearData = false;
}

void IscArray::bind(IscStatement *stmt, CAttrSqlVar * var)
{
	if ( !memcmp( arrayId, (ISC_QUAD*)var->sqldata, sizeof ( ISC_QUAD ) ) )
		return;

	clear();
	removeBufData();

	clearData = true;
	statement = stmt;
	arrayId = (ISC_QUAD*)var->sqldata;
	fetched = false;
	fetchedBinary = false;
	offset = 0;
	enType = enTypeArray;

	loadAttributes ( statement, var->relname, var->sqlname, var->sqlsubtype );
	// Zeroed: the server may return less than the whole array
	arrBufData = arrBufDataSize ? calloc(1, arrBufDataSize) : NULL;
}

// Describing a column must work for any array, so a size that cannot be
// handled is reported when the data is needed.
void IscArray::checkBufData()
{
	if ( !arrBufData )
		throw SQLEXCEPTION (RUNTIME_ERROR, "The array is too large to be read or written whole");
}

void IscArray::bind(Statement *stmt, char * sqldata)
{
	clear();
	clearData = true;

	arrayId = (ISC_QUAD*)sqldata;
	fetched = false;
	fetchedBinary = false;
	offset = 0;
}

void IscArray::removeBufData()
{
	if( arrBufData && clearData)
	{
		free(arrBufData);
		arrBufData = NULL;
	}
}

int IscArray::length()
{
	return arrBufDataSize;
}

void IscArray::getBytesFromArray()
{
	checkBufData();

	ISC_STATUS statusVector [20];
	IscConnection * connection = statement->connection;
	ISC_LONG lenbuf = arrBufDataSize;

	isc_tr_handle transactionHandle = NULL;
	isc_db_handle dbHandle = NULL;

	bool ret =
	    connection->GDS->_get_transaction_handle( statusVector, &transactionHandle, statement->startTransaction() )
	        ||
	    connection->GDS->_get_database_handle( statusVector, &dbHandle, connection->databaseHandle )
	        ||
	    connection->GDS->_array_get_slice(statusVector, &dbHandle, &transactionHandle,
	        arrayId, &arrDesc, arrBufData, &lenbuf);

	if ( ret )
		THROW_ISC_EXCEPTION_LEGACY (connection, statusVector);

	fetchedBinary = true;
}

void IscArray::getBinary(int pos, int length, void * address)
{
	if(!fetchedBinary)
		getBytesFromArray();

	memcpy(address, (char*)arrBufData+pos, length);
	offset += length;
}

int IscArray::getLength()
{
	if (!fetched)
		fetchArrayToString();

	return BinaryBlob::length();
}

int IscArray::getSegment(int offset, int length, void * address)
{
	if (!fetched)
		fetchArrayToString();

	return Stream::getSegment (offset, length, address);
}

void IscArray::fetchArrayToString()
{
	if(!fetchedBinary)
		getBytesFromArray();

	fetched = true;

	const char * ptSrc = (const char*)arrBufData;
	std::string text;
	// An apostrophe inside a quoted element is written twice.
	auto appendQuoted = [&text](const char* value, size_t length)
	{
		for (size_t n = 0; n < length; ++n)
		{
			text += value[n];
			if (value[n] == '\'')
				text += '\'';
		}
	};
	char number [64];
	const int decimals = getDecimals();
	const bool quoted = arrTypeElement == blr_text || arrTypeElement == blr_cstring ||
						arrTypeElement == blr_varying;

	switch (arrTypeElement)
	{
	case blr_text :
	case blr_cstring :
	case blr_varying :
	case blr_short :
	case blr_float :
	case blr_long :
	case blr_int64 :
	case blr_double :
		for (int i = 0; i < arrCountElement; i++, ptSrc += arrSizeElement)
		{
			if (quoted)
				text += i ? "','" : "{'";
			else
				text += i ? ',' : '{';

			switch (arrTypeElement)
			{
			case blr_text :
			case blr_cstring :
				appendQuoted(ptSrc, arrSizeElement);
				break;
			case blr_varying :
				appendQuoted(ptSrc, strnlen(ptSrc, arrSizeElement - 2));
				break;
			case blr_short :
				appendScaled(text, *(const short*)ptSrc, decimals);
				break;
			case blr_long :
				appendScaled(text, *(const int*)ptSrc, decimals);
				break;
			case blr_int64 :
				appendScaled(text, *(const long long*)ptSrc, decimals);
				break;
			case blr_float :
				snprintf(number, sizeof(number), "%.4g", *(const float*)ptSrc);
				text += number;
				break;
			case blr_double :
				snprintf(number, sizeof(number), "%.8g", *(const double*)ptSrc);
				text += number;
				break;
			}
		}
		if (!text.empty())
			text += quoted ? "'}" : "}";
	}

	putSegment((int)text.size(), text.c_str(), true);
}

void IscArray::writeBlob(char * sqldata)
{
	ISC_STATUS statusVector [20];
	IscConnection * connection = statement->connection;
	CFbDll * GDS = connection->GDS;

	arrayId = (ISC_QUAD*)sqldata;
	memset( arrayId, 0, sizeof ( ISC_QUAD ) );
	ISC_LONG len = getSegmentLength(0);

	isc_tr_handle transactionHandle = NULL;
	isc_db_handle dbHandle = NULL;

	bool ret =
	    GDS->_get_transaction_handle( statusVector, &transactionHandle, statement->startTransaction() )
	        ||
	    GDS->_get_database_handle( statusVector, &dbHandle, connection->databaseHandle )
	        ||
	    GDS->_array_put_slice ( statusVector, &dbHandle, &transactionHandle,
	        arrayId, &arrDesc, (char*) Stream::getSegment(0), &len );

	if ( ret )
		THROW_ISC_EXCEPTION_LEGACY (connection, statusVector);
}

void IscArray::writeBlob(char * sqldata, char *data, ISC_LONG length)
{
	ISC_STATUS statusVector [20];
	IscConnection * connection = statement->connection;
	CFbDll * GDS = connection->GDS;

	arrayId = (ISC_QUAD*)sqldata;
	memset( arrayId, 0, sizeof ( ISC_QUAD ) );

	isc_tr_handle transactionHandle = NULL;
	isc_db_handle dbHandle = NULL;

	bool ret =
	    GDS->_get_transaction_handle( statusVector, &transactionHandle, statement->startTransaction() )
	        ||
	    GDS->_get_database_handle( statusVector, &dbHandle, connection->databaseHandle )
	        ||
	    GDS->_array_put_slice ( statusVector, &dbHandle, &transactionHandle,
	        arrayId, &arrDesc, data, &length );

	if ( ret )
		THROW_ISC_EXCEPTION_LEGACY (connection, statusVector);
}

void IscArray::convStringToArray( char *data, int length )
{
	checkBufData();

	// Parse a terminated copy: the caller's text is neither bounded nor ours to write.
	std::string copy(data, length > 0 ? length : 0);
	data = &copy[0];
	length = (int)copy.size();

	char *ptCh, *ptSrc = data, *ptEnd = data + length;
	char * ptDst = (char*)arrBufData;
	int i=0;
	char delimiter;
	char * pt;
	int len,lenSrc;
	bool nextElement = false;
	const int decimals = getDecimals();

	memset ( arrBufData, 0, arrBufDataSize);

	SKIP_WHITE ( ptSrc );
	if ( *ptSrc=='{' )
	{
		ptSrc++;

		// The closing brace is not a part of the last element
		while ( ptEnd > ptSrc && ( !ptEnd[-1] || isspace( (unsigned char)ptEnd[-1] ) ) )
			--ptEnd;
		if ( ptEnd > ptSrc && ptEnd[-1] == '}' )
			--ptEnd;
		*ptEnd = '\0';
	}

	while( ptSrc < ptEnd && i<arrCountElement && *ptSrc != '}' )
	{
		if ( *ptSrc == ',' )
		{
			ptSrc++;

			if ( !nextElement )
			{
				if ( arrTypeElement == blr_text )
					memset ( ptDst, ' ', arrSizeElement );

				ptDst += arrSizeElement;
				i++;
			}
			else
				nextElement = false;

			continue;
		}

		ptCh = ptSrc;
		SKIP_WHITE(ptCh);

		if ( *ptCh == '\'' )
		{
			delimiter = *ptCh;
			++ptCh; // '\''
			ptSrc = ptCh;
			while ( *ptCh )
			{
				if ( *ptCh == delimiter )
				{
					if ( *(ptCh+1) == delimiter )
					{
						ptCh += 2;
						continue;
					}
					break;
				}
				++ptCh;
			}

			if ( *ptCh && *ptCh != delimiter && *ptCh != ',' )
				break;

			if ( *ptCh != ',' )
				nextElement = true;

			// Store one apostrophe for each pair.
			char * out = ptSrc;
			for (const char * in = ptSrc; in < ptCh; ++in)
			{
				*out++ = *in;
				if (*in == delimiter && in + 1 < ptCh && in[1] == delimiter)
					++in;
			}
			lenSrc = out - ptSrc;
		}
		else
		{
			delimiter = ',';
			ptSrc = ptCh;
			while ( *ptCh && *ptCh != delimiter )
				++ptCh;

			if ( *ptCh && *ptCh != delimiter )
				break;

			nextElement = false;
			lenSrc = ptCh - ptSrc;
			*ptCh = '\0';
		}

		if( ptCh == ptSrc && delimiter == ',' )
			ptSrc++;			// nothing between separators; '' is a value
		else
		{
			switch(arrTypeElement)
			{
			case blr_varying: 
				len = arrSizeElement - sizeof(short);
				if(lenSrc > len)
					lenSrc = len;
				if(lenSrc > 0)
				{
					pt = ptDst;
					do
						*pt++ = *ptSrc++;
					while ( --lenSrc );
				}
				else 
				{
					*(short*)ptDst = 0;
					break;
				}
				*pt = '\0';
				break;

			case blr_text:
				len = arrSizeElement;
				if(lenSrc > len)
					lenSrc = len;
				pt = ptDst;
				if ( lenSrc > 0 )
				{
					do
						*pt++ = *ptSrc++;
					while ( --lenSrc );
				}

				lenSrc = len - ( pt - ptDst );

				for ( ; lenSrc; --lenSrc )
					*pt++ = ' ';
				break;

			case blr_short :
				*(short*)ptDst = decimals ? (short)parseScaled(ptSrc, lenSrc, decimals, SHRT_MAX)
										  : (short)atoi(ptSrc);
				break;

			case blr_long :
				*(int*)ptDst = decimals ? (int)parseScaled(ptSrc, lenSrc, decimals, INT_MAX)
										: atol(ptSrc);
				break;

			case blr_quad :
			case blr_int64 :
				*(__int64*)ptDst = decimals ? (__int64)parseScaled(ptSrc, lenSrc, decimals, LLONG_MAX)
											: (__int64)strtoll(ptSrc, NULL, 10);
				break;

			case blr_float :
				*(float*)ptDst = (float)atof(ptSrc);
				break;

			case blr_double :
				*(double*)ptDst = (double)atof(ptSrc);
				break;
			}

			ptDst += arrSizeElement;
			ptSrc = ptCh + 1;
			i++;
		}
	}

	if ( arrTypeElement == blr_text && i < arrCountElement )
		memset ( ptDst, ' ', arrSizeElement * ( arrCountElement - i) );
}

void IscArray::writeStringHexToBlob(char * sqldata, char *data, int length)
{
	ISC_STATUS statusVector [20];
	IscConnection * connection = statement->connection;
	CFbDll * GDS = connection->GDS;
	ISC_QUAD *arrayId = (ISC_QUAD*)sqldata;

	memset( arrayId, 0, sizeof ( ISC_QUAD ) );

	convStringToArray ( data, length );

	ISC_LONG lenbuf = arrBufDataSize;

	isc_tr_handle transactionHandle = NULL;
	isc_db_handle dbHandle = NULL;

	bool ret =
	    GDS->_get_transaction_handle( statusVector, &transactionHandle, statement->startTransaction() )
	        ||
	    GDS->_get_database_handle( statusVector, &dbHandle, connection->databaseHandle )
	        ||
	    GDS->_array_put_slice ( statusVector, &dbHandle, &transactionHandle,
	        arrayId, &arrDesc, arrBufData, &lenbuf );

	if ( ret )
		THROW_ISC_EXCEPTION_LEGACY (connection, statusVector);
}

void IscArray::writeArray(Value * value)
{

	switch (value->type)
	{
	case BlobPtr:
		{
			char * ptDst = (char*)arrBufData;
			Blob *blob = value->data.blob;

			checkBufData();
			memset(ptDst, 0, arrBufDataSize);
			for (int offset = 0, len; (len = blob->getSegmentLength(offset)); offset += len)
			{
				if (len > arrBufDataSize - offset)
					throw SQLEXCEPTION (RUNTIME_ERROR, "The data is longer than the array");
				memcpy(&ptDst[offset],(char*) blob->getSegment (offset),len);
			}
		}
		break;

	case Varchar:
		convStringToArray ( value->data.string.string , value->data.string.length );
		break;

	case String:
		convStringToArray ( value->data.string.string , (int)strlen( value->data.string.string ) );
		break;
	} // End switch (value->type)

	ISC_STATUS statusVector [20];
	IscConnection * connection = statement->connection;
	ISC_LONG lenbuf = arrBufDataSize;

	memset( arrayId, 0, sizeof ( ISC_QUAD ));

	isc_tr_handle transactionHandle = NULL;
	isc_db_handle dbHandle = NULL;

	bool ret =
	    connection->GDS->_get_transaction_handle( statusVector, &transactionHandle, statement->startTransaction() )
	        ||
	    connection->GDS->_get_database_handle( statusVector, &dbHandle, connection->databaseHandle )
	        ||
	    connection->GDS->_array_put_slice( statusVector, &dbHandle, &transactionHandle,
	        arrayId, &arrDesc, arrBufData, &lenbuf);

	if (ret || lenbuf != arrBufDataSize)
		THROW_ISC_EXCEPTION_LEGACY (connection, statusVector);
}

}; // end namespace IscDbcLibrary
