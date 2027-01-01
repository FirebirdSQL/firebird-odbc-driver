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

// OdbcConvert.cpp: OdbcConvert class.
//
//////////////////////////////////////////////////////////////////////
#ifndef _WINDOWS
#include <wchar.h>
#endif
#include <memory.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>
#include "OdbcJdbc.h"
#include "OdbcEnv.h"
#include "OdbcDesc.h"
#include "OdbcStatement.h"
#include "OdbcConnection.h"
#include "OdbcError.h"
#include "IscDbc/Connection.h"
#include "DescRecord.h"
#include "IscDbc/SQLException.h"

#include "TemplateConvert.h"
#include "FirebirdTypes.h"
#include <vector>
#include <cmath>
#include <limits>
#include <string>
#include <type_traits>

#ifdef _BIG_ENDIAN // Big endian architectures (IBM PowerPC, Sun Sparc, HP PA-RISC, ... )
#define MAKEQUAD(b, a)      ((QUAD)(((int)(a)) | ((UQUAD)((int)(b))) << 32))
#define HI_LONG(l)			((int)(l))
#define LO_LONG(l)          ((int)(((UQUAD)(l) >> 32) & 0xFFFFFFFF))
#else
#define MAKEQUAD(a, b)      ((QUAD)(((unsigned int)(a)) | ((UQUAD)((int)(b))) << 32))
#define LO_LONG(l)          ((int)(l))
#define HI_LONG(l)          ((int)(((UQUAD)(l) >> 32) & 0xFFFFFFFF))
#endif

// The driver manager's idea of a wide character has to be the driver's
static_assert( sizeof( SQLWCHAR ) == sizeof( IscDbcLibrary::WideChar ), "SQLWCHAR must be UTF-16" );

namespace OdbcJdbcLibrary {

unsigned __int64 listScale[19];

static int init();
static int foo = init();

int init()
{
	listScale[0] = 1;

	for (int i = 1; i < sizeof(listScale)/sizeof(listScale[0]); i++)
		listScale[i] = listScale[i-1] * 10;

	return 0;
}

inline void setIndicatorPtr(SQLLEN* ptr, SQLLEN value, DescRecord* rec)
{
	if (!ptr)
		return;

	if (rec->isIndicatorSqlDa)
	{
		*(short*)ptr = (short)value;
	}
	else
	{
		*ptr = value;
	}
}

inline bool checkIndicatorPtr(SQLLEN* ptr, SQLLEN value, DescRecord* rec)
{
	if (!ptr) return false;
	return rec->isIndicatorSqlDa ? *(short*)ptr == (short)value : *ptr == value;
}

// When a numeric / date / time C type binds to SQL_C_WCHAR, route
// Firebird-side targets through the byte variant.  The wide variant would
// write UTF-16 code units that Firebird would reinterpret as raw bytes and
// store embedded NUL bytes as data.  These converters emit ASCII only
// (digits, sign, '.', ':', ' ', 'e', '*'), which is identical in every
// supported charset, so the byte variant is correct regardless of the
// column charset.  Application-owned targets keep the wide variant.
inline ADRESS_FUNCTION selectToStringConv(DescRecord *to,
                                          ADRESS_FUNCTION byteFn,
                                          ADRESS_FUNCTION wideFn)
{
	return to->isIndicatorSqlDa ? byteFn : wideFn;
}


//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

OdbcConvert::OdbcConvert(OdbcStatement * parent)
{
	parentStmt = parent;
	bIdentity = false;
	statusReturnData = false;
	tempBindOffsetPtr = 0;
	bindOffsetPtrTo = &tempBindOffsetPtr;
	bindOffsetPtrIndTo = &tempBindOffsetPtr;
	bindOffsetPtrFrom = &tempBindOffsetPtr;
	bindOffsetPtrIndFrom = &tempBindOffsetPtr;
}

void OdbcConvert::setZeroColumn(DescRecord * to, int rowNumber)
{
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	*(int*)pointer = rowNumber + 1;
	if (indicatorTo)
		setIndicatorPtr(indicatorTo, sizeof(int), to);
}

void OdbcConvert::setBindOffsetPtrTo(SQLLEN	*bindOffsetPtr, SQLLEN *bindOffsetPtrInd)
{
	if( bindOffsetPtr )
		bindOffsetPtrTo = bindOffsetPtr;
	else
		bindOffsetPtrTo = &tempBindOffsetPtr;

	if( bindOffsetPtrInd )
		bindOffsetPtrIndTo = bindOffsetPtrInd;
	else
		bindOffsetPtrIndTo = &tempBindOffsetPtr;
}

void OdbcConvert::setBindOffsetPtrFrom(SQLLEN *bindOffsetPtr, SQLLEN *bindOffsetPtrInd)
{
	if( bindOffsetPtr )
		bindOffsetPtrFrom = bindOffsetPtr;
	else
		bindOffsetPtrFrom = &tempBindOffsetPtr;

	if( bindOffsetPtrInd )
		bindOffsetPtrIndFrom = bindOffsetPtrInd;
	else
		bindOffsetPtrIndFrom = &tempBindOffsetPtr;
}

// The converters below read every integer C type as signed (SQL_C_*TINYINT as
// unsigned, except to text) and several ignore the scale of the parameter.
// A parameter whose value they would change goes through SQL_C_SBIGINT.
bool OdbcConvert::isWidenedParam(DescRecord * from, DescRecord * to)
{
	switch ( from->conciseType )
	{
	case SQL_C_TINYINT:
	case SQL_C_UTINYINT:
	case SQL_C_STINYINT:
	case SQL_C_SHORT:
	case SQL_C_SSHORT:
	case SQL_C_USHORT:
	case SQL_C_ULONG:
		return getBigintParamFunction ( from, to ) != NULL;
	}
	return false;
}

ADRESS_FUNCTION OdbcConvert::getBigintParamFunction(DescRecord * from, DescRecord * to)
{
	switch ( to->conciseType )
	{
	case SQL_C_SHORT:
	case SQL_C_SSHORT:
		return &OdbcConvert::convBigintToShort;
	case SQL_C_LONG:
	case SQL_C_SLONG:
		return &OdbcConvert::convBigintToLong;
	case SQL_C_SBIGINT:
		return &OdbcConvert::convBigintToBigint;
	case SQL_C_FLOAT:
		if ( from->scale || to->scale )
			return &OdbcConvert::convBigintToFloatWithScale;
		return &OdbcConvert::convBigintToFloat;
	case SQL_C_DOUBLE:
		if ( from->scale || to->scale )
			return &OdbcConvert::convBigintToDoubleWithScale;
		return &OdbcConvert::convBigintToDouble;
	case SQL_C_CHAR:
	case SQL_C_WCHAR:
		return &OdbcConvert::convBigintToString;
	}
	return NULL;
}

static int getCharLength( DescRecord * from, const char * text );

// The C types of FirebirdOdbc.h are read from text and sent as text
ADRESS_FUNCTION OdbcConvert::getFirebirdTypeFunction(DescRecord * from, DescRecord * to)
{
	if ( to->isIndicatorSqlDa )
	{
		if ( from->isIndicatorSqlDa || to->isBlobOrArray )
			return &OdbcConvert::notYetImplemented;

		// The server would round the value or drop the time zone
		switch ( to->conciseType )
		{
		case SQL_C_FLOAT:
		case SQL_C_DOUBLE:
			if ( from->conciseType == SQL_C_FB_DECFLOAT )
				return &OdbcConvert::refuseLegacyType;
			break;
		case SQL_C_DATE:
		case SQL_C_TYPE_DATE:
		case SQL_C_TIME:
		case SQL_C_TYPE_TIME:
		case SQL_C_TIMESTAMP:
		case SQL_C_TYPE_TIMESTAMP:
			return &OdbcConvert::refuseLegacyType;
		}
		to->headSqlVarPtr->setTypeText();
		return &OdbcConvert::convFirebirdTypeToText;
	}

	if ( !from->isIndicatorSqlDa )
		return &OdbcConvert::notYetImplemented;

	switch ( from->conciseType )
	{
	case SQL_C_CHAR:
	case SQL_C_WCHAR:
		switch ( from->type )
		{
		case JDBC_VARCHAR:
		case JDBC_WVARCHAR:
			return &OdbcConvert::convVarStringToFirebirdType;
		case JDBC_CHAR:
		case JDBC_WCHAR:
			return &OdbcConvert::convStringToFirebirdType;
		}
		return &OdbcConvert::notYetImplemented;	// a BLOB
	}
	return &OdbcConvert::refuseLegacyType;
}

int OdbcConvert::refuseLegacyType(DescRecord * from, DescRecord * to)
{
	parentStmt->postError ("07006", "Restricted data type attribute violation: this C type needs a column or parameter "
		"that the server gives and takes as text, see SetCompatBind in the documentation of the driver");
	return SQL_ERROR;
}

int OdbcConvert::convStringToFirebirdType(DescRecord * from, DescRecord * to)
{
	const char * text = (const char*)getAdressBindDataFrom((char*)from->dataPtr);
	return readFirebirdType( from, to, text, text ? getCharLength( from, text ) : 0 );
}

int OdbcConvert::convVarStringToFirebirdType(DescRecord * from, DescRecord * to)
{
	const char * text = (const char*)getAdressBindDataFrom((char*)from->dataPtr);
	return readFirebirdType( from, to, text + sizeof( short ), *(unsigned short*)text );
}

int OdbcConvert::readFirebirdType(DescRecord * from, DescRecord * to, const char * text, int length)
{
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	if ( checkIndicatorPtr( indicatorFrom, SQL_NULL_DATA, from ) )
	{
		if ( indicatorTo )
			setIndicatorPtr( indicatorTo, SQL_NULL_DATA, to );
		return SQL_SUCCESS;
	}
	if ( pointer )
	{
		if ( const char * state = textToFirebirdType( to->conciseType, text, length, pointer ) )
		{
			parentStmt->postError( state, "The value can't be converted to this C type" );
			return SQL_ERROR;
		}
	}
	if ( indicatorTo )
		setIndicatorPtr( indicatorTo, getFirebirdTypeSize( to->conciseType ), to );
	return SQL_SUCCESS;
}

int OdbcConvert::convFirebirdTypeToText(DescRecord * from, DescRecord * to)
{
	SQLPOINTER pointer = getAdressBindDataFrom((char*)from->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	if ( checkIndicatorPtr( indicatorFrom, SQL_NULL_DATA, from ) )
	{
		if ( indicatorTo )
			setIndicatorPtr( indicatorTo, SQL_NULL_DATA, to );
		return SQL_SUCCESS;
	}
	if ( !pointer )
	{
		parentStmt->postError( "HY009", "Invalid use of null pointer" );
		return SQL_ERROR;
	}

	std::string text;
	if ( const char * state = firebirdTypeToText( from->conciseType, pointer, text ) )
	{
		parentStmt->postError( state, "The value of the parameter isn't valid for this C type" );
		return SQL_ERROR;
	}

	if ( indicatorTo )
		setIndicatorPtr( indicatorTo, 0, to );
	to->allocateLocalDataPtr( (int)text.size() + 1 );
	memcpy( to->localDataPtr, text.c_str(), text.size() + 1 );
	to->headSqlVarPtr->setSqlLen( (short)text.size() );
	to->headSqlVarPtr->setSqlData( to->localDataPtr );
	return SQL_SUCCESS;
}

int OdbcConvert::convIntegerParam(DescRecord * from, DescRecord * to)
{
	SQLPOINTER pointer = getAdressBindDataFrom((char*)from->dataPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	QUAD value = 0;

	if ( pointer && !checkIndicatorPtr( indicatorFrom, SQL_NULL_DATA, from ) )
	{
		switch ( from->conciseType )
		{
		case SQL_C_STINYINT:
			value = *(signed char*)pointer;
			break;
		case SQL_C_TINYINT:
		case SQL_C_UTINYINT:
			value = *(unsigned char*)pointer;
			break;
		case SQL_C_USHORT:
			value = *(unsigned short*)pointer;
			break;
		case SQL_C_ULONG:
			value = *(unsigned int*)pointer;
			break;
		default:
			value = *(short*)pointer;
		}
	}

	SQLPOINTER dataPtrSave = from->dataPtr;
	SQLLEN * bindOffsetSave = bindOffsetPtrFrom;

	from->dataPtr = &value;
	bindOffsetPtrFrom = &tempBindOffsetPtr;

	int ret = (this->*getBigintParamFunction ( from, to ))( from, to );

	from->dataPtr = dataPtrSave;
	bindOffsetPtrFrom = bindOffsetSave;
	return ret;
}

ADRESS_FUNCTION OdbcConvert::getAdressFunction(DescRecord * from, DescRecord * to)
{
	bIdentity = false;

	if ( to->isIndicatorSqlDa )
		setHeadSqlVar ( to );

	if ( to->isIndicatorSqlDa && !from->isIndicatorSqlDa && isWidenedParam ( from, to ) )
		return &OdbcConvert::convIntegerParam;

	if ( getFirebirdTypeSize( from->conciseType ) || getFirebirdTypeSize( to->conciseType ) )
		return getFirebirdTypeFunction( from, to );

	if ( to->conciseType == SQL_C_GUID && from->isIndicatorSqlDa && !from->isBlobOrArray )
		switch ( from->type )
		{
		case JDBC_BINARY:
		case JDBC_VARBINARY:
		case JDBC_CHAR:
		case JDBC_VARCHAR:
		case JDBC_WCHAR:
		case JDBC_WVARCHAR:
			return &OdbcConvert::convColumnToGuid;
		}

	switch(from->conciseType)
	{
	case SQL_C_BIT:
	case SQL_C_TINYINT:
	case SQL_C_UTINYINT:
	case SQL_C_STINYINT:
		switch(to->conciseType)
		{
		case SQL_C_BIT:
			bIdentity = true;
			return &OdbcConvert::convTinyIntToBoolean;
		case SQL_C_TINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_STINYINT:
			bIdentity = true;
			return &OdbcConvert::convTinyIntToTinyInt;
		case SQL_C_SHORT:
		case SQL_C_USHORT:
		case SQL_C_SSHORT:
			bIdentity = true;
			return &OdbcConvert::convTinyIntToShort;
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			return &OdbcConvert::convTinyIntToLong;
		case SQL_C_FLOAT:
			return &OdbcConvert::convTinyIntToFloat;
		case SQL_C_DOUBLE:
			return &OdbcConvert::convTinyIntToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			return &OdbcConvert::convTinyIntToBigint;
		case SQL_C_CHAR:
			return &OdbcConvert::convTinyIntToString;
		case SQL_C_WCHAR:
			return selectToStringConv(to,
				&OdbcConvert::convTinyIntToString,
				&OdbcConvert::convTinyIntToStringW);
		case SQL_DECIMAL:
		case SQL_C_NUMERIC:
			return &OdbcConvert::convTinyIntToTagNumeric;
		case SQL_C_BINARY:
		case SQL_C_TYPE_DATE:
		case SQL_C_DATE:
		case SQL_C_TYPE_TIMESTAMP:
		case SQL_C_TIMESTAMP:
		case SQL_C_TYPE_TIME:
		case SQL_C_TIME:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_SHORT:
	case SQL_C_USHORT:
	case SQL_C_SSHORT:
		switch(to->conciseType)
		{
		case SQL_C_BIT:
			return &OdbcConvert::convShortToBoolean;
		case SQL_C_TINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_STINYINT:
			if ( from->scale || to->scale )
				return &OdbcConvert::convShortToTinyIntWithScale;
			return &OdbcConvert::convShortToTinyInt;
		case SQL_C_SHORT:
		case SQL_C_USHORT:
		case SQL_C_SSHORT:
			bIdentity = true;
			if ( from->scale || to->scale )
				return &OdbcConvert::convShortToShortWithScale;
			return &OdbcConvert::convShortToShort;
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			if ( from->scale || to->scale )
				return &OdbcConvert::convShortToLongWithScale;
			return &OdbcConvert::convShortToLong;
		case SQL_C_FLOAT:
			if ( from->scale || to->scale )
				return &OdbcConvert::convShortToFloatWithScale;
			return &OdbcConvert::convShortToFloat;
		case SQL_C_DOUBLE:
			if ( from->scale || to->scale )
				return &OdbcConvert::convShortToDoubleWithScale;
			return &OdbcConvert::convShortToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			return &OdbcConvert::convShortToBigint;
		case SQL_C_CHAR:
			return &OdbcConvert::convShortToString;
		case SQL_C_WCHAR:
			return selectToStringConv(to,
				&OdbcConvert::convShortToString,
				&OdbcConvert::convShortToStringW);
		case SQL_DECIMAL:
		case SQL_C_NUMERIC:
			return &OdbcConvert::convShortToTagNumeric;
		case SQL_C_BINARY:
		case SQL_C_TYPE_DATE:
		case SQL_C_DATE:
		case SQL_C_TYPE_TIMESTAMP:
		case SQL_C_TIMESTAMP:
		case SQL_C_TYPE_TIME:
		case SQL_C_TIME:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_LONG:
	case SQL_C_ULONG:
	case SQL_C_SLONG:
		switch(to->conciseType)
		{
		case SQL_C_BIT:
			return &OdbcConvert::convLongToBoolean;
		case SQL_C_TINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_STINYINT:
			if ( from->scale || to->scale )
				return &OdbcConvert::convLongToTinyIntWithScale;
			return &OdbcConvert::convLongToTinyInt;
		case SQL_C_SHORT:
		case SQL_C_USHORT:
		case SQL_C_SSHORT:
			if ( from->scale || to->scale )
				return &OdbcConvert::convLongToShortWithScale;
			return &OdbcConvert::convLongToShort;
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			bIdentity = true;
			if ( from->scale || to->scale )
				return &OdbcConvert::convLongToLongWithScale;
			return &OdbcConvert::convLongToLong;
		case SQL_C_FLOAT:
			if ( from->scale || to->scale )
				return &OdbcConvert::convLongToFloatWithScale;
			return &OdbcConvert::convLongToFloat;
		case SQL_C_DOUBLE:
			if ( from->scale || to->scale )
				return &OdbcConvert::convLongToDoubleWithScale;
			return &OdbcConvert::convLongToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			if ( from->scale || to->scale )
				return &OdbcConvert::convLongToBigintWithScale;
			return &OdbcConvert::convLongToBigint;
		case SQL_C_CHAR:
			return &OdbcConvert::convLongToString;
		case SQL_C_WCHAR:
			return selectToStringConv(to,
				&OdbcConvert::convLongToString,
				&OdbcConvert::convLongToStringW);
		case SQL_DECIMAL:
		case SQL_C_NUMERIC:
			return &OdbcConvert::convLongToTagNumeric;
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_FLOAT:
		switch(to->conciseType)
		{
		case SQL_C_BIT:
			return &OdbcConvert::convFloatToBoolean;
		case SQL_C_TINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_STINYINT:
			return &OdbcConvert::convFloatToTinyInt;
		case SQL_C_SHORT:
		case SQL_C_USHORT:
		case SQL_C_SSHORT:
			return &OdbcConvert::convFloatToShort;
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			return &OdbcConvert::convFloatToLong;
		case SQL_C_FLOAT:
			bIdentity = true;
			return &OdbcConvert::convFloatToFloat;
		case SQL_C_DOUBLE:
			return &OdbcConvert::convFloatToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			return &OdbcConvert::convFloatToBigint;
		case SQL_C_CHAR:
			return &OdbcConvert::convFloatToString;
		case SQL_C_WCHAR:
			return selectToStringConv(to,
				&OdbcConvert::convFloatToString,
				&OdbcConvert::convFloatToStringW);
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_DOUBLE:
		switch(to->conciseType)
		{
		case SQL_C_BIT:
			return &OdbcConvert::convDoubleToBoolean;
		case SQL_C_TINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_STINYINT:
			return &OdbcConvert::convDoubleToTinyInt;
		case SQL_C_SHORT:
		case SQL_C_USHORT:
		case SQL_C_SSHORT:
			return &OdbcConvert::convDoubleToShort;
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			return &OdbcConvert::convDoubleToLong;
		case SQL_C_FLOAT:
			return &OdbcConvert::convDoubleToFloat;
		case SQL_C_DOUBLE:
			bIdentity = true;
			return &OdbcConvert::convDoubleToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			return &OdbcConvert::convDoubleToBigint;
		case SQL_C_CHAR:
			return &OdbcConvert::convDoubleToString;
		case SQL_C_WCHAR:
			return selectToStringConv(to,
				&OdbcConvert::convDoubleToString,
				&OdbcConvert::convDoubleToStringW);
		case SQL_DECIMAL:
		case SQL_C_NUMERIC:
			return &OdbcConvert::convDoubleToTagNumeric;
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_SBIGINT:
	case SQL_C_UBIGINT:
		switch(to->conciseType)
		{
		case SQL_C_BIT:
			return &OdbcConvert::convBigintToBoolean;
		case SQL_C_TINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_STINYINT:
			return &OdbcConvert::convBigintToTinyInt;
		case SQL_C_SHORT:
		case SQL_C_USHORT:
		case SQL_C_SSHORT:
			return &OdbcConvert::convBigintToShort;
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			return &OdbcConvert::convBigintToLong;
		case SQL_C_FLOAT:
			if ( from->scale || to->scale )
				return &OdbcConvert::convBigintToFloatWithScale;
			return &OdbcConvert::convBigintToFloat;
		case SQL_C_DOUBLE:
			if ( from->scale || to->scale )
				return &OdbcConvert::convBigintToDoubleWithScale;
			return &OdbcConvert::convBigintToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			bIdentity = true;
			return &OdbcConvert::convBigintToBigint;
		case SQL_C_BINARY:
			return &OdbcConvert::convBigintToBinary;
		case SQL_C_CHAR:
			return &OdbcConvert::convBigintToString;
		case SQL_C_WCHAR:
			return selectToStringConv(to,
				&OdbcConvert::convBigintToString,
				&OdbcConvert::convBigintToStringW);
		case SQL_DECIMAL:
		case SQL_C_NUMERIC:
			return &OdbcConvert::convBigintToTagNumeric;
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_DECIMAL:
	case SQL_C_NUMERIC:
		switch(to->conciseType)
		{
		case SQL_C_BIT:
			return &OdbcConvert::convNumericToBoolean;
		case SQL_C_TINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_STINYINT:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::convTagNumericToTinyInt;
			return &OdbcConvert::convNumericToTinyInt;
		case SQL_C_SHORT:
		case SQL_C_USHORT:
		case SQL_C_SSHORT:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::convTagNumericToShort;
			return &OdbcConvert::convNumericToShort;
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::convTagNumericToLong;
			return &OdbcConvert::convNumericToLong;
		case SQL_C_FLOAT:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::convTagNumericToFloat;
			return &OdbcConvert::convNumericToFloat;
		case SQL_C_DOUBLE:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::convTagNumericToDouble;
			return &OdbcConvert::convNumericToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::convTagNumericToBigint;
			return &OdbcConvert::convNumericToBigint;
		case SQL_DECIMAL:
		case SQL_C_NUMERIC:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::convTagNumericToBigint;
			bIdentity = true;
			return &OdbcConvert::convNumericToTagNumeric;
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_DATE:
	case SQL_C_TYPE_DATE:
		switch(to->conciseType)
		{
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			return &OdbcConvert::convDateToLong;
		case SQL_C_FLOAT:
			return &OdbcConvert::convDateToFloat;
		case SQL_C_DOUBLE:
			return &OdbcConvert::convDateToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			return &OdbcConvert::convDateToBigint;
		case SQL_C_DATE:
		case SQL_C_TYPE_DATE:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::transferTagDateToDate;
			bIdentity = true;
			return &OdbcConvert::convDateToTagDate;
		case SQL_C_TYPE_TIMESTAMP:
		case SQL_C_TIMESTAMP:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::transferTagDateToDateTime;
			return &OdbcConvert::convDateToTagTimestamp;
		case SQL_C_BINARY:
			return &OdbcConvert::convDateToBinary;
		case SQL_C_CHAR:
			return &OdbcConvert::convDateToString;
		case SQL_C_WCHAR:
			return selectToStringConv(to,
				&OdbcConvert::convDateToString,
				&OdbcConvert::convDateToStringW);
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_TIME:
	case SQL_C_TYPE_TIME:
		switch(to->conciseType)
		{
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			return &OdbcConvert::convTimeToLong;
		case SQL_C_FLOAT:
			return &OdbcConvert::convTimeToFloat;
		case SQL_C_DOUBLE:
			return &OdbcConvert::convTimeToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			return &OdbcConvert::convTimeToBigint;
		case SQL_C_TIME:
		case SQL_C_TYPE_TIME:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::transferTagTimeToTime;
			bIdentity = true;
			return &OdbcConvert::convTimeToTagTime;
		case SQL_C_TYPE_TIMESTAMP:
		case SQL_C_TIMESTAMP:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::transferTagTimeToDateTime;
			return &OdbcConvert::convTimeToTagTimestamp;
		case SQL_C_BINARY:
			return &OdbcConvert::convTimeToBinary;
		case SQL_C_CHAR:
			return &OdbcConvert::convTimeToString;
		case SQL_C_WCHAR:
			return selectToStringConv(to,
				&OdbcConvert::convTimeToString,
				&OdbcConvert::convTimeToStringW);
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_TYPE_TIMESTAMP:
	case SQL_C_TIMESTAMP:
		switch(to->conciseType)
		{
		case SQL_C_DOUBLE:
			return &OdbcConvert::convDateTimeToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			return &OdbcConvert::convDateTimeToBigint;
		case SQL_C_DATE:
		case SQL_C_TYPE_DATE:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::transferTagDateTimeToDate;
			return &OdbcConvert::convDateTimeToTagDate;
		case SQL_C_TIME:
		case SQL_C_TYPE_TIME:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::transferTagDateTimeToTime;
			return &OdbcConvert::convDateTimeToTagTime;
		case SQL_C_TYPE_TIMESTAMP:
		case SQL_C_TIMESTAMP:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::transferTagDateTimeToDateTime;
			bIdentity = true;
			return &OdbcConvert::convDateTimeToTagDateTime;
		case SQL_C_BINARY:
			return &OdbcConvert::convDateTimeToBinary;
		case SQL_C_CHAR:
			return &OdbcConvert::convDateTimeToString;
		case SQL_C_WCHAR:
			return selectToStringConv(to,
				&OdbcConvert::convDateTimeToString,
				&OdbcConvert::convDateTimeToStringW);
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_BINARY:
		switch(to->conciseType)
		{
		case SQL_C_TINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_STINYINT:
			if ( to->isIndicatorSqlDa )
			{
				to->headSqlVarPtr->setTypeText();
				return &OdbcConvert::transferBinaryStringToAllowedType;
			}
			return &OdbcConvert::convBlobToTinyInt;
		case SQL_C_SHORT:
		case SQL_C_USHORT:
		case SQL_C_SSHORT:
			if ( to->isIndicatorSqlDa )
			{
				to->headSqlVarPtr->setTypeText();
				return &OdbcConvert::transferBinaryStringToAllowedType;
			}
			return &OdbcConvert::convBlobToShort;
		case SQL_C_LONG:
		case SQL_C_ULONG:
		case SQL_C_SLONG:
			if ( to->isIndicatorSqlDa )
			{
				to->headSqlVarPtr->setTypeText();
				return &OdbcConvert::transferBinaryStringToAllowedType;
			}
			return &OdbcConvert::convBlobToLong;
		case SQL_C_FLOAT:
			if ( to->isIndicatorSqlDa )
			{
				to->headSqlVarPtr->setTypeText();
				return &OdbcConvert::transferBinaryStringToAllowedType;
			}
			return &OdbcConvert::convBlobToFloat;
		case SQL_C_DOUBLE:
			if ( to->isIndicatorSqlDa )
			{
				to->headSqlVarPtr->setTypeText();
				return &OdbcConvert::transferBinaryStringToAllowedType;
			}
			return &OdbcConvert::convBlobToDouble;
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
			if ( to->isIndicatorSqlDa )
			{
				to->headSqlVarPtr->setTypeText();
				return &OdbcConvert::transferBinaryStringToAllowedType;
			}
			return &OdbcConvert::convBlobToBigint;
		case SQL_C_BINARY:
			if ( to->isIndicatorSqlDa )
				return &OdbcConvert::convBinaryToBlob;
			else if ( to->isZeroColumn )
				return &OdbcConvert::convLongToLong;
			return &OdbcConvert::convBlobToBlob;
		case SQL_C_CHAR:
		case SQL_C_WCHAR:
			if ( to->isIndicatorSqlDa )
			{
				if ( to->isBlobOrArray )
					return &OdbcConvert::convBinaryToBlob;
				to->headSqlVarPtr->setTypeText();
				return &OdbcConvert::transferBinaryToText;
			}
			return to->conciseType == SQL_C_CHAR ? &OdbcConvert::convBlobToString : &OdbcConvert::convBlobToStringW;
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	case SQL_C_CHAR:
		if ( from->isIndicatorSqlDa && ( from->type == JDBC_BINARY || from->type == JDBC_VARBINARY ) )
		{
			if ( to->conciseType == SQL_C_CHAR )
				return &OdbcConvert::convOctetsToString;
			if ( to->conciseType == SQL_C_WCHAR )
				return &OdbcConvert::convOctetsToStringW;
		}
		if ( from->type == JDBC_VARCHAR || from->type == JDBC_LONGVARCHAR || ( from->isIndicatorSqlDa && from->type == JDBC_VARBINARY ) )
		{
			switch(to->conciseType) // Varying
			{
			case SQL_C_TINYINT:
			case SQL_C_UTINYINT:
			case SQL_C_STINYINT:
				return &OdbcConvert::convVarStringToTinyInt;
			case SQL_C_LONG:
			case SQL_C_ULONG:
			case SQL_C_SLONG:
				return &OdbcConvert::convVarStringToLong;
			case SQL_C_SHORT:
			case SQL_C_USHORT:
			case SQL_C_SSHORT:
				return &OdbcConvert::convVarStringToShort;
			case SQL_C_FLOAT:
				return &OdbcConvert::convVarStringToFloat;
			case SQL_C_DOUBLE:
				return &OdbcConvert::convVarStringToDouble;
			case SQL_C_SBIGINT:
			case SQL_C_UBIGINT:
				return &OdbcConvert::convVarStringToBigint;
			case SQL_C_CHAR:
				if ( from->isIndicatorSqlDa && from->dataBlobPtr )
					return &OdbcConvert::convBlobToString;
				bIdentity = true;
				if ( parentStmt->isResultSetFromSystemCatalog )
					return &OdbcConvert::convVarStringSystemToString;
				else
					return &OdbcConvert::convVarStringToString;
			case SQL_C_WCHAR:
				if ( from->isIndicatorSqlDa && from->dataBlobPtr )
					return &OdbcConvert::convBlobToStringW;
				if ( parentStmt->isResultSetFromSystemCatalog )
					return &OdbcConvert::convVarStringSystemToStringW;
				else
					return &OdbcConvert::convVarStringToStringW;
			case SQL_C_BINARY:
				if ( from->isIndicatorSqlDa && from->dataBlobPtr )
					return &OdbcConvert::convBlobToBlob;
				return &OdbcConvert::convVarStringToBinary;
			default:
				return &OdbcConvert::notYetImplemented;
			}
		}
		else 
		{
			if ( to->isIndicatorSqlDa && to->headSqlVarPtr->isReplaceForParamArray() )
			{
				to->headSqlVarPtr->setTypeText();
				return &OdbcConvert::transferArrayStringToAllowedType;
			}

			switch(to->conciseType) // Text
			{
			case SQL_C_LONG:
			case SQL_C_ULONG:
			case SQL_C_SLONG:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToAllowedType;
				}
				return &OdbcConvert::convStringToLong;
			case SQL_C_TINYINT:
			case SQL_C_UTINYINT:
			case SQL_C_STINYINT:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToTinyInt;
				}
				return &OdbcConvert::convStringToTinyInt;
			case SQL_C_SHORT:
			case SQL_C_USHORT:
			case SQL_C_SSHORT:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToAllowedType;
				}
				return &OdbcConvert::convStringToShort;
			case SQL_C_FLOAT:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToAllowedType;
				}
				return &OdbcConvert::convStringToFloat;
			case SQL_C_DOUBLE:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToAllowedType;
				}
				return &OdbcConvert::convStringToDouble;
			case SQL_C_SBIGINT:
			case SQL_C_UBIGINT:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToAllowedType;
				}
				return &OdbcConvert::convStringToBigint;
			case SQL_C_CHAR:
				if ( to->type == SQL_VARCHAR || to->type == SQL_LONGVARCHAR )
				{
					if ( to->isIndicatorSqlDa )
					{
						if ( to->isBlobOrArray )
							return &OdbcConvert::convStringToBlob;
						to->headSqlVarPtr->setTypeText();
						return &OdbcConvert::transferStringToAllowedType;
					}
					return &OdbcConvert::convStringToVarString;
				}
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToAllowedType;
				}
				bIdentity = true;
				return &OdbcConvert::convStringToString;
			case SQL_C_WCHAR:
				if ( to->type == SQL_VARCHAR || to->type == SQL_LONGVARCHAR )
				{
					if ( to->isIndicatorSqlDa )
					{
						if ( to->isBlobOrArray )
							return &OdbcConvert::convStringToBlob;
						to->headSqlVarPtr->setTypeText();
						return &OdbcConvert::transferStringToAllowedType;
					}
					return &OdbcConvert::convStringToVarString;
				}
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToAllowedType;
				}
				return &OdbcConvert::convStringToStringW;
			case SQL_C_BINARY:
				if ( to->isIndicatorSqlDa )
					return &OdbcConvert::convStringToBlob;
				return &OdbcConvert::convStringToBinary;
			case SQL_C_DATE:
			case SQL_C_TYPE_DATE:
			case SQL_C_TIME:
			case SQL_C_TYPE_TIME:
			case SQL_C_TYPE_TIMESTAMP:
			case SQL_C_TIMESTAMP:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToDateTime;
				}
			default:
				return &OdbcConvert::notYetImplemented;
			}
		}
		break;

	case SQL_C_WCHAR:
		if ( from->type == JDBC_VARCHAR || from->type == JDBC_WVARCHAR || from->type == JDBC_LONGVARCHAR || from->type == JDBC_WLONGVARCHAR )
		{
			switch(to->conciseType) // Varying
			{
			case SQL_C_TINYINT:
			case SQL_C_UTINYINT:
			case SQL_C_STINYINT:
				return &OdbcConvert::convVarStringWToTinyInt;
			case SQL_C_LONG:
			case SQL_C_ULONG:
			case SQL_C_SLONG:
				return &OdbcConvert::convVarStringWToLong;
			case SQL_C_SHORT:
			case SQL_C_USHORT:
			case SQL_C_SSHORT:
				return &OdbcConvert::convVarStringWToShort;
			case SQL_C_FLOAT:
				return &OdbcConvert::convVarStringWToFloat;
			case SQL_C_DOUBLE:
				return &OdbcConvert::convVarStringWToDouble;
			case SQL_C_SBIGINT:
			case SQL_C_UBIGINT:
				return &OdbcConvert::convVarStringWToBigint;
			case SQL_C_CHAR:
				if ( from->isIndicatorSqlDa && from->dataBlobPtr )
					return &OdbcConvert::convBlobToString;
				if ( parentStmt->isResultSetFromSystemCatalog )
					return &OdbcConvert::convVarStringSystemToString;
				else
					return &OdbcConvert::convVarStringToString;
			case SQL_C_WCHAR:
				if ( from->isIndicatorSqlDa && from->dataBlobPtr )
					return &OdbcConvert::convBlobToStringW;
				bIdentity = true;
				if ( parentStmt->isResultSetFromSystemCatalog )
					return &OdbcConvert::convVarStringSystemToStringW;
				else
					return &OdbcConvert::convVarStringToStringW;
			case SQL_C_BINARY:
				if ( from->isIndicatorSqlDa && from->dataBlobPtr )
					return &OdbcConvert::convBlobToBlob;
				return &OdbcConvert::convVarStringToString;
			default:
				return &OdbcConvert::notYetImplemented;
			}
		}
		else 
		{
			if ( to->isIndicatorSqlDa && to->headSqlVarPtr->isReplaceForParamArray() )
			{
				to->headSqlVarPtr->setTypeText();
				return &OdbcConvert::transferArrayStringToAllowedType;
			}

			switch(to->conciseType) // Text
			{
			case SQL_C_LONG:
			case SQL_C_ULONG:
			case SQL_C_SLONG:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringWToAllowedType;
				}
				return &OdbcConvert::convStringToLong;
			case SQL_C_TINYINT:
			case SQL_C_UTINYINT:
			case SQL_C_STINYINT:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringToTinyInt;
				}
				return &OdbcConvert::convStringToTinyInt;
			case SQL_C_SHORT:
			case SQL_C_USHORT:
			case SQL_C_SSHORT:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringWToAllowedType;
				}
				return &OdbcConvert::convStringToShort;
			case SQL_C_FLOAT:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringWToAllowedType;
				}
				return &OdbcConvert::convStringToFloat;
			case SQL_C_DOUBLE:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringWToAllowedType;
				}
				return &OdbcConvert::convStringToDouble;
			case SQL_C_SBIGINT:
			case SQL_C_UBIGINT:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringWToAllowedType;
				}
				return &OdbcConvert::convStringToBigint;
			case SQL_C_CHAR:
				if ( to->type == SQL_VARCHAR || to->type == SQL_LONGVARCHAR )
				{
					if ( to->isIndicatorSqlDa )
					{
						if ( to->isBlobOrArray )
							return &OdbcConvert::convStringWToBlob;
						to->headSqlVarPtr->setTypeText();
						return &OdbcConvert::transferStringWToAllowedType;
					}
					return &OdbcConvert::convStringToVarString;
				}
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringWToAllowedType;
				}
				return &OdbcConvert::convStringToString;
			case SQL_C_WCHAR:
				if ( to->type == SQL_VARCHAR || to->type == SQL_LONGVARCHAR )
				{
					if ( to->isIndicatorSqlDa )
					{
						if ( to->isBlobOrArray )
							return &OdbcConvert::convStringWToBlob;
						to->headSqlVarPtr->setTypeText();
						return &OdbcConvert::transferStringWToAllowedType;
					}
					return &OdbcConvert::convStringToVarString;
				}
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					if ( to->type == JDBC_WVARCHAR || to->type == JDBC_WCHAR )
						return &OdbcConvert::transferStringWToAllowedType;
					return &OdbcConvert::transferStringToAllowedType;
				}
				bIdentity = true;
				return &OdbcConvert::convStringToStringW;
			case SQL_C_BINARY:
				if ( to->isIndicatorSqlDa )
					return &OdbcConvert::convStringWToBlob;
				return &OdbcConvert::convStringToString;
			case SQL_C_DATE:
			case SQL_C_TYPE_DATE:
			case SQL_C_TIME:
			case SQL_C_TYPE_TIME:
			case SQL_C_TYPE_TIMESTAMP:
			case SQL_C_TIMESTAMP:
				if ( to->isIndicatorSqlDa )
				{
					to->headSqlVarPtr->setTypeText();
					return &OdbcConvert::transferStringWToDateTime;
				}
			default:
				return &OdbcConvert::notYetImplemented;
			}
		}
		break;
	case SQL_C_GUID:
		switch(to->conciseType)
		{
		case SQL_C_CHAR:
		case SQL_C_WCHAR:
			if ( to->isIndicatorSqlDa )
			{
				// Input parameter.  Firebird describes BINARY(n) / VARBINARY(n)
				// as (VAR)CHAR(n) CHARACTER SET OCTETS and the driver maps both
				// to SQL_C_CHAR, so raw bytes vs. text is decided from the
				// sqlvar, not from conciseType.  setTypeText() turns a
				// SQL_VARYING slot into SQL_TEXT so the converters write at
				// offset 0 with no length prefix (a no-op for SQL_TEXT; the
				// charset is kept either way).
				const bool octets = to->headSqlVarPtr->isBinary()
					|| to->headSqlVarPtr->isVarBinary();
				to->headSqlVarPtr->setTypeText();
				if ( octets )
					return &OdbcConvert::convGuidToBinary;
				return &OdbcConvert::convGuidToString;
			}
			// Columns are never described as SQL_GUID, so this isn't reached
			if ( to->conciseType == SQL_C_WCHAR )
				return &OdbcConvert::convGuidToStringW;
			return &OdbcConvert::convGuidToString;
		default:
			return &OdbcConvert::notYetImplemented;
		}
		break;

	default:
		return &OdbcConvert::notYetImplemented;
	}
	return NULL;
}

inline 
SQLPOINTER OdbcConvert::getAdressBindDataFrom(char * pointer)
{
	return pointer ? (SQLPOINTER)(pointer + *bindOffsetPtrFrom) : NULL;
}

inline
SQLLEN * OdbcConvert::getAdressBindIndFrom(char * pointer)
{
	return pointer ? (SQLLEN *)(pointer + *bindOffsetPtrIndFrom) : NULL; 
}

inline 
SQLPOINTER OdbcConvert::getAdressBindDataTo(char * pointer)
{
	return pointer ? (SQLPOINTER)(pointer + *bindOffsetPtrTo) : NULL;
}

inline
SQLLEN * OdbcConvert::getAdressBindIndTo(char * pointer)
{
	return pointer ? (SQLLEN *)(pointer + *bindOffsetPtrIndTo) : NULL;
}

// A sqlda target keeps its null flag between executes, so a transfer that is not
// null has to clear the flag a previous null left behind, the same way
// ODBCCONVERT_CHECKNULL_COMMON and ODBCCONVERT_CHECKNULL_SQLDA below do.  An
// application target gets its indicator written with the transferred length by
// the converter itself, so nothing is cleared there.
#define ODBCCONVERT_CHECKNULL(pointerTo)					\
	if( checkIndicatorPtr( indicatorFrom, SQL_NULL_DATA, from ) ) \
	{														\
		if ( indicatorTo )									\
			setIndicatorPtr( indicatorTo, SQL_NULL_DATA, to ); \
		if ( pointerTo )									\
			*(char*)pointerTo = 0;                          \
		return SQL_SUCCESS;									\
	}														\
	else if ( indicatorTo && to->isIndicatorSqlDa )			\
		setIndicatorPtr( indicatorTo, 0, to );				\
	if ( !pointerTo )										\
		return SQL_SUCCESS;

#define ODBCCONVERT_CHECKNULLW(pointerTo)					\
	if( checkIndicatorPtr( indicatorFrom, SQL_NULL_DATA, from ) ) \
	{														\
		if ( indicatorTo )									\
			setIndicatorPtr( indicatorTo, SQL_NULL_DATA, to ); \
		if ( pointerTo && to->length >= (int)sizeof(WideChar) )	\
			*(WideChar*)pointerTo = 0;						\
		return SQL_SUCCESS;									\
	}														\
	else if ( indicatorTo && to->isIndicatorSqlDa )			\
		setIndicatorPtr( indicatorTo, 0, to );				\
	if ( !pointerTo )										\
		return SQL_SUCCESS;

#define ODBCCONVERT_CHECKNULL_COMMON(C_TYPE_TO)				\
	if ( from->isIndicatorSqlDa )							\
	{														\
		if( checkIndicatorPtr( indicatorFrom, SQL_NULL_DATA, from ) ) \
		{													\
			if ( indicatorTo )								\
				setIndicatorPtr( indicatorTo, SQL_NULL_DATA, to ); \
			if ( pointer )									\
				*(C_TYPE_TO*)pointer = 0;                   \
			return SQL_SUCCESS;								\
		}													\
		else if ( indicatorTo )								\
			setIndicatorPtr( indicatorTo, sizeof(C_TYPE_TO), to ); \
	}														\
	else /* if ( to->isIndicatorSqlDa ) */					\
	{														\
		if( checkIndicatorPtr( indicatorFrom, SQL_NULL_DATA, from ) ) \
		{													\
			if ( indicatorTo )                              \
				setIndicatorPtr( indicatorTo, SQL_NULL_DATA, to ); \
			return SQL_SUCCESS;								\
		}													\
		else if ( indicatorTo )								\
			setIndicatorPtr( indicatorTo, 0, to );			\
	}														\
	if ( !pointer )											\
		return SQL_SUCCESS;

#define ODBCCONVERT_CHECKNULL_SQLDA							\
	if( checkIndicatorPtr( indicatorFrom, SQL_NULL_DATA, from ) ) \
	{														\
		if ( indicatorTo )									\
			setIndicatorPtr( indicatorTo, SQL_NULL_DATA, to );	\
		return SQL_SUCCESS;									\
	}														\
	else if ( indicatorTo )									\
		setIndicatorPtr( indicatorTo, 0, to );				\

#define GET_LEN_FROM_OCTETLENGTHPTR			\
	if ( octetLengthPtr )					\
	{										\
		if ( *octetLengthPtr == SQL_NTS )	\
			len = (int)strlen ( pointerFrom );	\
		else								\
			len = *octetLengthPtr;			\
	}										\
	else									\
		len = (int)strlen(pointerFrom);		\

// The length of a wide parameter in code units. The application gives it in bytes.
static int getWideLength( const WideChar * text, const SQLLEN * octetLengthPtr )
{
	if ( !octetLengthPtr || *octetLengthPtr == SQL_NTS )
		return (int)wideLength( text );
	return *octetLengthPtr > 0 ? (int)wideLength( text, *octetLengthPtr / sizeof( WideChar ) ) : 0;
}

// Text converted to UTF-16 is kept in localDataPtr, for the next SQLGetData calls
struct WideBuffer
{
	int capacity;
	int length;

	WideChar * text() { return (WideChar*)( this + 1 ); }

	static WideBuffer * of( DescRecord * record )
	{
		return (WideBuffer*)record->localDataPtr;
	}

	static WideBuffer * allocate( DescRecord * record, int capacity )
	{
		if ( !record->isLocalDataPtr || of( record )->capacity < capacity )
		{
			record->allocateLocalDataPtr( (int)( sizeof( WideBuffer ) + ( capacity + 1 ) * sizeof( WideChar ) ) );
			of( record )->capacity = capacity;
		}
		of( record )->length = 0;
		return of( record );
	}
};

// Returns the text, or the rest of it, for one SQLGetData call or a bound column
int OdbcConvert::returnWideText(DescRecord * from, DescRecord * to, WideBuffer * buffer, WideChar * pointerTo, SQLLEN * indicatorTo, bool fetched, bool keepOffset)
{
	SQLRETURN ret = SQL_SUCCESS;
	const int dataRemaining = buffer->length - from->dataOffset;

	if ( !to->length )
		;
	else if ( !dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData )
	{
		from->dataOffset = 0;
		ret = SQL_NO_DATA;
	}
	else
	{
		from->startedReturnSQLData = true;
		const int len = MIN( dataRemaining, MAX( 0, to->length / (int)sizeof( WideChar ) - 1 ) );

		if ( pointerTo && to->length >= (int)sizeof( WideChar ) )
		{
			memcpy( pointerTo, buffer->text() + from->dataOffset, len * sizeof( WideChar ) );
			pointerTo[len] = 0;

			if ( !keepOffset )
				from->dataOffset += len;

			if ( len && len < dataRemaining )
			{
				parentStmt->postError( new OdbcError( 0, "01004", "Data truncated" ) );
				ret = SQL_SUCCESS_WITH_INFO;
			}
		}
	}

	if ( indicatorTo )
		setIndicatorPtr( indicatorTo, dataRemaining * sizeof( WideChar ), to );

	return ret;
}

// Returns ASCII text to the application, as SQL_C_CHAR or SQL_C_WCHAR
int OdbcConvert::returnAsciiText(const char * text, int len, DescRecord * to, SQLPOINTER pointer, SQLLEN * indicatorTo, bool wide)
{
	const int unit = wide ? sizeof( WideChar ) : 1;
	const int room = to->length / unit;		// with the terminator
	const int copy = MIN( len, MAX( 0, room - 1 ) );

	if ( room > 0 )
	{
		if ( wide )
		{
			for ( int i = 0; i < copy; ++i )
				((WideChar*)pointer)[i] = (unsigned char)text[i];
			((WideChar*)pointer)[copy] = 0;
		}
		else
		{
			memcpy( pointer, text, copy );
			((char*)pointer)[copy] = 0;
		}
	}

	if ( indicatorTo )
		setIndicatorPtr( indicatorTo, len * unit, to );

	if ( copy == len )
		return SQL_SUCCESS;

	parentStmt->postError( new OdbcError( 0, "01004", "Data truncated" ) );
	return SQL_SUCCESS_WITH_INFO;
}

// Digits after the decimal point may be cut off, but not those before it
int OdbcConvert::returnNumberText(const char * text, int len, DescRecord * to, SQLPOINTER pointer, SQLLEN * indicatorTo, bool wide)
{
	const int room = to->length / ( wide ? (int)sizeof( WideChar ) : 1 );
	const char * point = strchr( text, '.' );
	const int needed = point && !strpbrk( text, "eE" ) ? (int)( point - text ) : len;

	// Without a buffer only the length is asked for
	if ( room > 0 && room <= needed )
	{
		if ( wide )
			*(WideChar*)pointer = 0;
		else
			*(char*)pointer = 0;
		if ( indicatorTo )
			setIndicatorPtr( indicatorTo, len * ( wide ? (int)sizeof( WideChar ) : 1 ), to );
		parentStmt->postError( new OdbcError( 0, "22003", "Numeric value out of range" ) );
		return SQL_ERROR;
	}

	return returnAsciiText( text, len, to, pointer, indicatorTo, wide );
}

// Original source from IscDbc/Value.cpp
template <typename T>
static int formatNumber( T number, int scale, int maxScale, char * string )
{
	if ( number == 0 )
	{
		strcpy( string, "0" );
		return 1;
	}

	if ( scale < -maxScale )
	{
		strcpy( string, "***" );
		return 3;
	}

	unsigned long long magnitude = number;	// the lowest value has no positive counterpart
	const bool negative = number < 0;
	if ( negative )
		magnitude = 0 - magnitude;

	char temp[100], *p = temp;
	int n;
	for ( n = 0; magnitude; magnitude /= 10, --n )
	{
		if ( scale && scale == n )
			*p++ = '.';
		*p++ = '0' + (char)( magnitude % 10 );
	}

	if ( scale <= n )
	{
		for ( ; n > scale; --n )
			*p++ = '0';
		*p++ = '.';
	}

	char *q = string;
	if ( negative )
		*q++ = '-';
	while ( p > temp )
		*q++ = *--p;
	*q = 0;
	return (int)( q - string );
}

// Date and time values are 8 bytes that need not be aligned in a message buffer
// or in the application's rows.
static inline QUAD loadQuad( const void * source )
{
	QUAD value;
	memcpy(&value, source, sizeof(value));
	return value;
}

// Signedness of an integer buffer. Server buffers are signed; application ones
// follow their C type.
static bool isUnsignedBuffer(const DescRecord* record)
{
	return !record->isIndicatorSqlDa &&
		(record->conciseType == SQL_C_UTINYINT || record->conciseType == SQL_C_USHORT ||
		 record->conciseType == SQL_C_ULONG || record->conciseType == SQL_C_UBIGINT);
}

template<typename Source>
static double numberAsDouble(const DescRecord* from, Source value)
{
	if constexpr (std::is_integral_v<Source> && !std::is_same_v<Source, bool>)
		if (isUnsignedBuffer(from))
			return (double)static_cast<std::make_unsigned_t<Source>>(value);
	return (double)value;
}

// The application is told when a result loses its decimals.
int OdbcConvert::fractionLost(const DescRecord* to)
{
	return to->isIndicatorSqlDa ? SQL_SUCCESS
		: parentStmt->sqlReturn(SQL_SUCCESS_WITH_INFO, "01S07", "Fractional truncation");
}

// Stores a number, failing with 22003 when an integer target cannot hold it.
template<typename Target, typename Source>
int OdbcConvert::storeNumber(DescRecord* from, DescRecord* to, Target* target, Source value)
{
	if constexpr (std::is_integral_v<Target> && !std::is_same_v<Target, bool>)
	{
		using Unsigned = std::make_unsigned_t<Target>;
		const bool toUnsigned = isUnsignedBuffer(to);
		const UQUAD signBit = (UQUAD)1 << (sizeof(Target) * 8 - 1);
		const UQUAD highest = toUnsigned ? signBit - 1 + signBit : signBit - 1;
		bool fits;
		bool exact = true;
		UQUAD bits = 0;

		if constexpr (std::is_floating_point_v<Source>)
		{
			const double whole = std::trunc((double)value);
			const double limit = (double)highest + 1.0;
			exact = whole == (double)value;
			fits = whole < limit && whole >= (toUnsigned ? 0.0 : -(double)signBit);	// NaN fails
			if (fits)
				bits = whole < 0 ? (UQUAD)0 - (UQUAD)(-whole) : (UQUAD)whole;
		}
		else
		{
			bool negative = false;
			if constexpr (std::is_same_v<Source, bool>)
				bits = value;
			else if (isUnsignedBuffer(from))
				bits = static_cast<std::make_unsigned_t<Source>>(value);
			else
			{
				const QUAD number = static_cast<std::make_signed_t<Source>>(value);
				negative = number < 0;
				bits = (UQUAD)number;
			}
			fits = negative ? !toUnsigned && (UQUAD)0 - bits <= signBit : bits <= highest;
		}

		if (!fits)
			return parentStmt->sqlReturn(SQL_ERROR, "22003", "Numeric value out of range");
		*target = (Target)(Unsigned)bits;
		if (!exact)
			return fractionLost(to);
	}
	else if constexpr (std::is_integral_v<Source> && !std::is_same_v<Source, bool>)
		*target = isUnsignedBuffer(from)
			? (Target)static_cast<std::make_unsigned_t<Source>>(value)
			: (Target)static_cast<std::make_signed_t<Source>>(value);
	else
		*target = (Target)value;

	return SQL_SUCCESS;
}

#define ODBCCONVERT_CONV(TYPE_FROM,C_TYPE_FROM,TYPE_TO,C_TYPE_TO)								\
int OdbcConvert::conv##TYPE_FROM##To##TYPE_TO(DescRecord * from, DescRecord * to)				\
{																								\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);								\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL_COMMON(C_TYPE_TO);													\
																								\
	return storeNumber(from, to, (C_TYPE_TO*)pointer,	\
					   *(C_TYPE_FROM*)getAdressBindDataFrom((char*)from->dataPtr));	\
}																								\

#define ODBCCONVERT_BIGINT_CONV( TYPE_TO, C_TYPE_TO )											\
int OdbcConvert::convBigintTo##TYPE_TO(DescRecord * from, DescRecord * to)						\
{																								\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);								\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL_COMMON(C_TYPE_TO);													\
																								\
	QUAD val = loadQuad(getAdressBindDataFrom( (char*)from->dataPtr ));							\
																								\
	bool exact = true;																			\
	if ( to->scale != from->scale )																\
	{																							\
		if ( to->scale > from->scale )															\
		{	\
			const QUAD factor = listScale[to->scale-from->scale];	\
			if ( val > (std::numeric_limits<QUAD>::max)() / factor ||	\
				 val < (std::numeric_limits<QUAD>::min)() / factor )	\
				return parentStmt->sqlReturn(SQL_ERROR, "22003", "Numeric value out of range");	\
			val *= factor;	\
		}	\
		else /* if ( to->scale < from->scale )	*/												\
		{																						\
			const QUAD divisor = listScale[from->scale - to->scale];	\
			const QUAD remainder = val % divisor;	\
			val /= divisor;	\
			exact = !remainder;	\
			if ( to->scale && remainder >= divisor / 2 )	\
				++val;	\
			else if ( to->scale && remainder <= -(divisor / 2) )	\
				--val;	\
		}																						\
	}																							\
																								\
	const int rc = storeNumber(from, to, (C_TYPE_TO*)pointer, val);	\
	return rc == SQL_SUCCESS && !exact ? fractionLost(to) : rc;	\
}																								\

#define ODBCCONVERT_WITH_SCALE_CONV(TYPE_FROM,C_TYPE_FROM,TYPE_TO,C_TYPE_TO)					\
int OdbcConvert::conv##TYPE_FROM##To##TYPE_TO##WithScale(DescRecord * from, DescRecord * to)	\
{																								\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);								\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL_COMMON(C_TYPE_TO);													\
																								\
	double val = numberAsDouble(from, *(C_TYPE_FROM*)getAdressBindDataFrom( (char*)from->dataPtr));			\
																								\
	if ( to->scale )																			\
		val *= (QUAD)listScale[to->scale];														\
																								\
	if ( from->scale )																			\
		val /= (QUAD)listScale[from->scale];													\
																								\
	return storeNumber(from, to, (C_TYPE_TO*)pointer, val);	\
}																								\

// SQL_NUMERIC_STRUCT holds a 128 bit magnitude, least significant byte first.
static std::string numericDigits( const SQL_NUMERIC_STRUCT &number )
{
	SQLCHAR value[SQL_MAX_NUMERIC_LEN];
	memcpy( value, number.val, sizeof(value) );
	std::string digits;
	bool rest = true;
	while ( rest )
	{
		unsigned remainder = 0;
		rest = false;
		for ( int i = SQL_MAX_NUMERIC_LEN - 1; i >= 0; --i )
		{
			remainder = remainder * 256 + value[i];
			value[i] = (SQLCHAR)( remainder / 10 );
			remainder %= 10;
			rest = rest || value[i];
		}
		digits.insert( digits.begin(), (char)( '0' + remainder ) );
	}
	return digits;
}

// The value as an integer with the given scale. False if it does not fit.
static bool numericToQuad( const SQL_NUMERIC_STRUCT &number, int scale, QUAD &value, bool &exact )
{
	const std::string digits = numericDigits( number );
	const int wanted = (int)digits.size() + scale - number.scale;
	const UQUAD limit = (UQUAD)(std::numeric_limits<QUAD>::max)() + ( number.sign ? 0 : 1 );
	UQUAD magnitude = 0;

	if ( digits != "0" )
		for ( int i = 0; i < wanted; ++i )
		{
			const unsigned digit = i < (int)digits.size() ? digits[i] - '0' : 0;
			if ( magnitude > ( limit - digit ) / 10 )
				return false;
			magnitude = magnitude * 10 + digit;
		}

	exact = wanted >= (int)digits.size() ||
			digits.find_first_not_of( '0', wanted > 0 ? wanted : 0 ) == std::string::npos;
	if ( !exact && scale && wanted >= 0 && digits[wanted] >= '5' && ++magnitude > limit )
		return false;

	value = (QUAD)( number.sign ? magnitude : (UQUAD)0 - magnitude );
	return true;
}

#define ODBCCONVERTTAG_NUMERIC_CONV(TYPE_TO,C_TYPE_TO)											\
int OdbcConvert::convTagNumericTo##TYPE_TO(DescRecord * from, DescRecord * to)					\
{																								\
	C_TYPE_TO * pointer = (C_TYPE_TO*)getAdressBindDataTo((char*)to->dataPtr);					\
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL_COMMON(C_TYPE_TO);													\
																								\
	SQL_NUMERIC_STRUCT number;																	\
	memcpy( &number, getAdressBindDataFrom((char*)from->dataPtr), sizeof(number) );				\
																								\
	QUAD val;																					\
	bool exact;																					\
	if ( !numericToQuad( number, to->scale, val, exact ) )										\
		return parentStmt->sqlReturn(SQL_ERROR, "22003", "Numeric value out of range");			\
																								\
	const int rc = storeNumber(from, to, pointer, val);											\
	return rc == SQL_SUCCESS && !exact ? fractionLost(to) : rc;									\
}																								\

#define ODBCCONVERTTAG_NUMERIC_CONV_FLOAT(TYPE_TO,C_TYPE_TO)									\
int OdbcConvert::convTagNumericTo##TYPE_TO(DescRecord * from, DescRecord * to)					\
{																								\
	C_TYPE_TO * pointer = (C_TYPE_TO*)getAdressBindDataTo((char*)to->dataPtr);					\
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL_COMMON(C_TYPE_TO);													\
																								\
	SQL_NUMERIC_STRUCT number;																	\
	memcpy( &number, getAdressBindDataFrom((char*)from->dataPtr), sizeof(number) );				\
																								\
	double val = 0;																				\
	for ( int i = SQL_MAX_NUMERIC_LEN - 1; i >= 0; --i )										\
		val = val * 256 + number.val[i];														\
	if ( number.scale > 0 )																		\
		val /= std::pow( 10.0, number.scale );													\
	else if ( number.scale < 0 )																\
		val *= std::pow( 10.0, -number.scale );													\
																								\
	return storeNumber(from, to, pointer, number.sign ? val : -val);							\
}																								\

#define ODBCCONVERT_CONVTAGNUMERIC(TYPE_FROM,C_TYPE_FROM)										\
int OdbcConvert::conv##TYPE_FROM##ToTagNumeric(DescRecord * from, DescRecord * to)				\
{																								\
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);								\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL( pointer );															\
																								\
	C_TYPE_FROM input; \
	memcpy(&input, getAdressBindDataFrom((char*)from->dataPtr), sizeof(input)); \
	SQL_NUMERIC_STRUCT numeric = {}; \
	numeric.precision = (SQLCHAR)from->precision; \
	numeric.scale = (SQLSCHAR)from->scale; \
	numeric.sign = input < 0 ? 0 : 1; \
	UQUAD magnitude = (UQUAD)input; \
	if (input < 0) magnitude = (UQUAD)0 - magnitude; \
	for (size_t i = 0; i < sizeof(magnitude); ++i, magnitude >>= 8) \
		numeric.val[i] = (SQLCHAR)(magnitude & 0xff); \
	memcpy(pointer, &numeric, sizeof(numeric)); \
	if ( indicatorTo )																			\
		setIndicatorPtr( indicatorTo,  sizeof ( tagSQL_NUMERIC_STRUCT ), to );					\
																								\
	return SQL_SUCCESS;																			\
}																								\

#define ODBCCONVERT_CONVROUND(TYPE_FROM,C_TYPE_FROM,TYPE_TO,C_TYPE_TO)							\
int OdbcConvert::conv##TYPE_FROM##To##TYPE_TO(DescRecord * from, DescRecord * to)				\
{																								\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);								\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL_COMMON(C_TYPE_TO);													\
																								\
	C_TYPE_FROM valFrom = *(C_TYPE_FROM*)getAdressBindDataFrom((char*)from->dataPtr);			\
	if ( to->scale )																			\
		valFrom *= (C_TYPE_FROM)(QUAD)listScale[to->scale];										\
	const double value = (double)valFrom;														\
	const double rounded = std::trunc(value < 0 ? value - 0.5 : value + 0.5);					\
																								\
	const int rc = storeNumber(from, to, (C_TYPE_TO*)pointer, rounded);							\
	return rc == SQL_SUCCESS && rounded != value ? fractionLost(to) : rc;						\
}																								\

// Store converted text in a character parameter. The converters write it to a
// local buffer first: the parameter's own buffer has no room for a terminating
// NUL, and a value that does not fit has to fail instead of being cut.
int OdbcConvert::setParamText( DescRecord * to, char * pointer, const char * text, int len )
{
	if ( len >= 0 && to->isBlobOrArray && to->dataBlobPtr && to->dataBlobPtr->isClob() )
	{
		// pointer is the place of the BLOB id, the text goes into a new BLOB
		to->dataBlobPtr->writeBlob( pointer, (char*)text, len );
		return SQL_SUCCESS;
	}

	if ( len < 0 || (SQLULEN)len > (SQLULEN)to->length )
	{
		if ( parentStmt )
			parentStmt->postError( new OdbcError( 0, "22001", "String data, right truncation" ) );
		return SQL_ERROR;
	}

	memcpy( pointer, text, len );
	to->headSqlVarPtr->setSqlLen( (short)len );

	return SQL_SUCCESS;
}

#define ODBCCONVERT_CONV_TO_STRING(TYPE_FROM,C_TYPE_FROM,DEF_SCALE)									\
int OdbcConvert::conv##TYPE_FROM##ToString(DescRecord * from, DescRecord * to)						\
{																									\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);									\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);								\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);						\
																									\
	ODBCCONVERT_CHECKNULL( pointer );																\
																									\
	char text[128];																					\
	const int len = formatNumber( *(C_TYPE_FROM*)getAdressBindDataFrom((char*)from->dataPtr),		\
						-from->scale, DEF_SCALE, text );											\
																									\
	if ( to->isIndicatorSqlDa )																		\
		return setParamText( to, (char*)pointer, text, len );										\
																									\
	return returnNumberText( text, len, to, pointer, indicatorTo, false );							\
}																									\

// getAdressFunction routes Firebird-side targets to the byte variant (see
// selectToStringConv), so the wide variants only run against buffers of the application.
#define ODBCCONVERT_CONV_TO_STRINGW(TYPE_FROM,C_TYPE_FROM,DEF_SCALE)								\
int OdbcConvert::conv##TYPE_FROM##ToStringW(DescRecord * from, DescRecord * to)						\
{																									\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);									\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);								\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);						\
																									\
	ODBCCONVERT_CHECKNULLW( pointer );																\
																									\
	char text[128];																					\
	const int len = formatNumber( *(C_TYPE_FROM*)getAdressBindDataFrom((char*)from->dataPtr),		\
						-from->scale, DEF_SCALE, text );											\
																									\
	return returnNumberText( text, len, to, pointer, indicatorTo, true );							\
}																									\

#define ODBCCONVERT_CONV_TO_BINARY(TYPE_FROM,C_TYPE_FROM,DEF_SCALE)								\
int OdbcConvert::conv##TYPE_FROM##ToBinary(DescRecord * from, DescRecord * to)					\
{																								\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);								\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL( pointer );															\
																								\
	int len = to->length;																		\
																								\
	if ( !len && to->dataPtr)																	\
		*(short*)to->dataPtr = '0';																\
	else																						\
	{																							\
		C_TYPE_FROM number = *(C_TYPE_FROM*)getAdressBindDataFrom((char*)from->dataPtr);		\
		short *strbin = (short*)pointer;														\
		int scale = -from->scale;																\
																								\
		if (number == 0)																		\
		{																						\
			len = 1;																			\
			*strbin = '0';																		\
		}																						\
		else if (scale < -DEF_SCALE)															\
		{																						\
			len = 3;																			\
			*strbin++ = '*';																	\
			*strbin++ = '*';																	\
			*strbin++ = '*';																	\
		}																						\
		else																					\
		{																						\
			bool negative = false;																\
																								\
			if (number < 0)																		\
			{																					\
				number = -number;																\
				negative = true;																\
			}																					\
																								\
			char temp [100], *p = temp;															\
			int n;																				\
			for (n = 0; number; number /= 10, --n)												\
			{																					\
				if (scale && scale == n)														\
					*p++ = '.';																	\
				*p++ = '0' + (char) (number % 10);												\
			}																					\
																								\
			if (scale <= n)																		\
			{																					\
				for (; n > scale; --n)															\
					*p++ = '0';																	\
				*p++ = '.';																		\
			}																					\
																								\
			short *q = strbin;																	\
			int l=0;																			\
																								\
			if (negative)																		\
				*q++ = '-',++l;																	\
																								\
			if ( p - temp > len - l )															\
				p = temp + len - l;																\
																								\
			while (p > temp)																	\
				*q++ = *--p;																	\
																								\
			len = q - strbin;																	\
		}																						\
	}																							\
																								\
	if ( to->isIndicatorSqlDa ) {																\
		to->headSqlVarPtr->setSqlLen(len << 1);													\
	} else																						\
	if ( indicatorTo )																			\
		setIndicatorPtr( indicatorTo, len << 1, to );											\
																								\
	return SQL_SUCCESS;																			\
}																								\

#define ODBCCONVERT_BLOB_CONV(TYPE_TO,C_TYPE_TO)												\
int OdbcConvert::convBlob##To##TYPE_TO(DescRecord * from, DescRecord * to)						\
{																								\
	SQLRETURN ret = SQL_SUCCESS;																\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);								\
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL( pointer );															\
																								\
	char * ptBlob = (char*)getAdressBindDataFrom((char*)from->dataPtr);							\
	Blob *& blob = from->dataBlobPtr;															\
	int dataRemaining = 0;																		\
																								\
	if ( blob )																					\
	{																							\
		bool directOpen = false;																\
		bool fetched = from->currentFetched == parentStmt->getCurrentFetched();					\
																								\
		if ( !fetched || !from->dataOffset )													\
		{																						\
			from->dataOffset = 0;																\
			from->startedReturnSQLData = false;													\
			if ( !fetched || blob->getOffset() )												\
			{																					\
				if ( parentStmt->isStaticCursor() )												\
					blob->attach ( ptBlob, parentStmt->isStaticCursor(), false );				\
				else if ( blob->isArray() || !statusReturnData )								\
					blob->bind ( *parentStmt, ptBlob );											\
				else																			\
				{																				\
					blob->directOpenBlob ( ptBlob );											\
					directOpen = true;															\
				}																				\
			}																					\
			from->currentFetched = parentStmt->getCurrentFetched();								\
		}																						\
																								\
		dataRemaining = blob->length() - from->dataOffset;										\
																								\
		if ( !to->length )																		\
			;																					\
		else if (!dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData)	\
		{																						\
			from->dataOffset = 0;																\
			ret = SQL_NO_DATA;																	\
		}																						\
		else																					\
		{																						\
			from->startedReturnSQLData = true;													\
			int len = MIN(dataRemaining, MAX(0, (int)sizeof(C_TYPE_TO)));						\
			int lenRead;																		\
																								\
			if ( pointer )																		\
			{																					\
				if ( len > 0 )																	\
				{																				\
					if ( blob->isArray() )														\
						blob->getBinary (from->dataOffset, len, pointer);						\
					else if ( directOpen )														\
						blob->directFetchBlob((char*)pointer, len, lenRead);					\
					else																		\
						blob->getBytes (from->dataOffset, len, pointer);						\
				}																				\
																								\
				if ( len && len < dataRemaining )												\
				{																				\
					OdbcError *error = parentStmt->postError( new OdbcError( 0, "01004", "Data truncated" ) ); \
					ret = SQL_SUCCESS_WITH_INFO;												\
				}																				\
			}																					\
		}																						\
																								\
		if ( directOpen )																		\
			blob->directCloseBlob();															\
	}																							\
																								\
	if ( indicatorTo && !to->isIndicatorSqlDa )													\
		setIndicatorPtr( indicatorTo, sizeof(C_TYPE_TO), to );									\
																								\
	return ret;																					\
}																								\

int OdbcConvert::notYetImplemented(DescRecord * from, DescRecord * to)
{ 
	parentStmt->postError ("07006", "Restricted data type attribute violation");
	return SQL_ERROR; 
}

////////////////////////////////////////////////////////////////////////
// Guid
////////////////////////////////////////////////////////////////////////

// Format a SQLGUID as the 36-char canonical UUID string (8-4-4-4-12 hex,
// upper-case, no NUL counted).  `out` must hold at least GUID_STRING_LEN + 1
// bytes.  Returns snprintf's character count — always GUID_STRING_LEN for a
// well-formed call, or negative on a (practically impossible) encoding error.
// A GUID never formats to any other length, so callers treat
// "result != GUID_STRING_LEN" as a hard error rather than clamping.
static int formatGuidCanonical(char* out, size_t cap, const SQLGUID* g)
{
	return snprintf(out, cap,
		"%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
		(unsigned int) g->Data1, g->Data2, g->Data3,
		g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3],
		g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
}

// Write SQLGUID as the 36-char canonical UUID string.
//
// Firebird side (to->isIndicatorSqlDa): the text is staged in
// DescRecord::localDataPtr and sqldata is pointed at it, the idiom
// transferStringToAllowedType uses, instead of being written into the wire
// buffer directly.  That buffer is whatever Firebird described for the slot:
// it may be SQL_VARYING (2-byte length prefix), shorter than 36 bytes
// (CHAR(1), VARCHAR(10)), or a UTF8 / UNICODE_FSS text that the driver maps
// to SQL_C_WCHAR (a CHAR(36) UTF8 slot is 144 bytes).  The dispatch has
// already called setTypeText(); Sqlda::checkAndRebuild() then rebuilds the
// message from the new type and length, and Firebird itself reports the
// truncation when the slot cannot hold 36 chars.
//
// Application side: copy into the bound buffer honoring its size, report
// the full length via the indicator and 01004 when it does not fit.
int OdbcConvert::convGuidToString(DescRecord * from, DescRecord * to)
{
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	if ( to->isIndicatorSqlDa )
	{
		ODBCCONVERT_CHECKNULL_SQLDA;
	}
	else
	{
		ODBCCONVERT_CHECKNULL( pointer );
	}

	SQLGUID *g = (SQLGUID*)getAdressBindDataFrom((char*)from->dataPtr);

	char buf[GUID_STRING_LEN + 1];
	if ( formatGuidCanonical(buf, sizeof(buf), g) != GUID_STRING_LEN )
	{
		if ( parentStmt )
			parentStmt->postError( new OdbcError( 0, "HY000", "Internal error formatting GUID" ) );
		return SQL_ERROR;
	}

	if ( to->isIndicatorSqlDa )
	{
		// allocateLocalDataPtr() frees any previous buffer first, so the
		// staging area is always exactly GUID_STRING_LEN + 1 bytes.
		to->allocateLocalDataPtr( GUID_STRING_LEN + 1 );
		memcpy( to->localDataPtr, buf, GUID_STRING_LEN );
		to->headSqlVarPtr->setSqlLen( (short)GUID_STRING_LEN );
		to->headSqlVarPtr->setSqlData( to->localDataPtr );
		return SQL_SUCCESS;
	}

	int outlen = to->length;
	SQLRETURN ret = SQL_SUCCESS;
	int copy = GUID_STRING_LEN;
	if ( outlen <= GUID_STRING_LEN )
	{
		copy = outlen > 0 ? outlen - 1 : 0;
		if ( parentStmt )
			parentStmt->postError( new OdbcError( 0, "01004", "Data truncated" ) );
		ret = SQL_SUCCESS_WITH_INFO;
	}
	if ( copy > 0 )
		memcpy( pointer, buf, copy );
	if ( outlen > 0 )
		pointer[copy] = 0;

	if ( indicatorTo )
		setIndicatorPtr( indicatorTo, GUID_STRING_LEN, to );

	return ret;
}

int OdbcConvert::convGuidToStringW(DescRecord * from, DescRecord * to)
{
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointer );

	char text[GUID_STRING_LEN + 1];
	formatGuidCanonical( text, sizeof( text ), (SQLGUID*)getAdressBindDataFrom((char*)from->dataPtr) );
	return returnAsciiText( text, GUID_STRING_LEN, to, pointer, indicatorTo, true );
}

// Write SQLGUID as 16 bytes in canonical UUID byte order (Data1/2/3
// big-endian, Data4 unchanged) into a Firebird (VAR)CHAR(n) CHARACTER SET
// OCTETS parameter, i.e. BINARY(n) / VARBINARY(n).  Input parameters only;
// the dispatch has already called setTypeText(), so the write goes at
// offset 0 of the wire buffer and sqllen reports the 16 bytes.
int OdbcConvert::convGuidToBinary(DescRecord * from, DescRecord * to)
{
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLGUID *g = (SQLGUID*)getAdressBindDataFrom((char*)from->dataPtr);

	unsigned char buf[GUID_BINARY_LEN];
	buf[0]  = (unsigned char)((g->Data1 >> 24) & 0xFF);
	buf[1]  = (unsigned char)((g->Data1 >> 16) & 0xFF);
	buf[2]  = (unsigned char)((g->Data1 >>  8) & 0xFF);
	buf[3]  = (unsigned char)( g->Data1        & 0xFF);
	buf[4]  = (unsigned char)((g->Data2 >>  8) & 0xFF);
	buf[5]  = (unsigned char)( g->Data2        & 0xFF);
	buf[6]  = (unsigned char)((g->Data3 >>  8) & 0xFF);
	buf[7]  = (unsigned char)( g->Data3        & 0xFF);
	memcpy(buf + 8, g->Data4, 8);

	// A slot shorter than 16 bytes cannot hold a GUID, and a truncated GUID
	// is corrupt rather than merely short, so this is a hard error.  ODBC
	// SQLSTATE 22001 "String data, right truncation".
	if ( (int)to->length < GUID_BINARY_LEN )
	{
		if ( parentStmt )
			parentStmt->postError( new OdbcError( 0, "22001",
				"String data, right truncation - GUID requires 16 bytes" ) );
		return SQL_ERROR;
	}

	memcpy( pointer, buf, GUID_BINARY_LEN );
	to->headSqlVarPtr->setSqlLen( GUID_BINARY_LEN );

	return SQL_SUCCESS;
}

static int hexDigit( char c )
{
	if ( c >= '0' && c <= '9' )
		return c - '0';
	c |= 0x20;
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// 16 bytes in the order of the text, as GEN_UUID() returns them. false if the text isn't a GUID.
static bool parseGuid( const char * text, int length, unsigned char * bytes )
{
	while ( length > 0 && text[length - 1] == ' ' )		// CHAR columns
		--length;
	if ( length == GUID_STRING_LEN + 2 && text[0] == '{' && text[length - 1] == '}' )
	{
		++text;
		length -= 2;
	}
	if ( length != GUID_STRING_LEN )
		return false;

	for ( int i = 0; i < GUID_STRING_LEN; )
		if ( i == 8 || i == 13 || i == 18 || i == 23 )
		{
			if ( text[i++] != '-' )
				return false;
		}
		else
		{
			const int high = hexDigit( text[i] ), low = hexDigit( text[i + 1] );
			if ( high < 0 || low < 0 )
				return false;
			*bytes++ = (unsigned char)( high << 4 | low );
			i += 2;
		}
	return true;
}

// A binary column with 16 bytes, or a text column with the text of a GUID
int OdbcConvert::convColumnToGuid(DescRecord * from, DescRecord * to)
{
	const char * data = (const char*)getAdressBindDataFrom((char*)from->dataPtr);
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	if ( checkIndicatorPtr( indicatorFrom, SQL_NULL_DATA, from ) )
	{
		if ( indicatorTo )
			setIndicatorPtr( indicatorTo, SQL_NULL_DATA, to );
		return SQL_SUCCESS;
	}

	int length;
	if ( from->type == JDBC_VARBINARY || from->type == JDBC_VARCHAR || from->type == JDBC_WVARCHAR )
	{
		length = *(unsigned short*)data;
		data += sizeof( short );
	}
	else
		length = from->type == JDBC_BINARY ? (int)from->length : getCharLength( from, data );

	unsigned char bytes[GUID_BINARY_LEN];
	if ( from->type == JDBC_BINARY || from->type == JDBC_VARBINARY )
	{
		if ( length != GUID_BINARY_LEN )
		{
			parentStmt->postError( "22003", "A binary value needs 16 bytes to be a GUID" );
			return SQL_ERROR;
		}
		memcpy( bytes, data, GUID_BINARY_LEN );
	}
	else if ( !parseGuid( data, length, bytes ) )
	{
		parentStmt->postError( "22018", "The text is not a GUID" );
		return SQL_ERROR;
	}

	if ( pointer )
	{
		SQLGUID guid;
		guid.Data1 = (unsigned)bytes[0] << 24 | bytes[1] << 16 | bytes[2] << 8 | bytes[3];
		guid.Data2 = (unsigned short)( bytes[4] << 8 | bytes[5] );
		guid.Data3 = (unsigned short)( bytes[6] << 8 | bytes[7] );
		memcpy( guid.Data4, bytes + 8, 8 );
		memcpy( pointer, &guid, sizeof( guid ) );
	}
	if ( indicatorTo )
		setIndicatorPtr( indicatorTo, sizeof( SQLGUID ), to );
	return SQL_SUCCESS;
}


////////////////////////////////////////////////////////////////////////
// TinyInt
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_CONV(TinyInt,char,Boolean,bool);
ODBCCONVERT_CONV(TinyInt,char,TinyInt,char);
ODBCCONVERT_CONV(TinyInt,unsigned char,Short,short);
ODBCCONVERT_CONV(TinyInt,unsigned char,Long,int);
ODBCCONVERT_CONV(TinyInt,unsigned char,Float,float);
ODBCCONVERT_CONV(TinyInt,unsigned char,Double,double);
ODBCCONVERT_CONV(TinyInt,unsigned char,Bigint,QUAD);
ODBCCONVERT_CONV_TO_STRING(TinyInt,char,3);
ODBCCONVERT_CONV_TO_STRINGW(TinyInt,char,3);
ODBCCONVERT_CONVTAGNUMERIC(TinyInt,unsigned char);

////////////////////////////////////////////////////////////////////////
// Short
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_CONV(Short,short,Boolean,bool);
ODBCCONVERT_CONV(Short,short,TinyInt,char);
ODBCCONVERT_CONV(Short,short,Short,short);
ODBCCONVERT_CONV(Short,short,Long,int);
ODBCCONVERT_CONV(Short,short,Float,float);
ODBCCONVERT_CONV(Short,short,Double,double);
ODBCCONVERT_WITH_SCALE_CONV(Short,short,TinyInt,char);
ODBCCONVERT_WITH_SCALE_CONV(Short,short,Short,short);
ODBCCONVERT_WITH_SCALE_CONV(Short,short,Long,int);
ODBCCONVERT_WITH_SCALE_CONV(Short,short,Float,float);
ODBCCONVERT_WITH_SCALE_CONV(Short,short,Double,double);
ODBCCONVERT_WITH_SCALE_CONV(Short,short,Bigint,QUAD);
ODBCCONVERT_CONV(Short,short,Bigint,QUAD);
ODBCCONVERT_CONV_TO_STRING(Short,short,5);
ODBCCONVERT_CONV_TO_STRINGW(Short,short,5);
ODBCCONVERT_CONVTAGNUMERIC(Short,short);

////////////////////////////////////////////////////////////////////////
// Long
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_CONV(Long,int,Boolean,bool);
ODBCCONVERT_CONV(Long,int,TinyInt,char);
ODBCCONVERT_CONV(Long,int,Short,short);
ODBCCONVERT_CONV(Long,int,Long,int);
ODBCCONVERT_CONV(Long,int,Float,float);
ODBCCONVERT_CONV(Long,int,Double,double);
ODBCCONVERT_CONV(Long,int,Bigint,QUAD);
ODBCCONVERT_WITH_SCALE_CONV(Long,int,TinyInt,char);
ODBCCONVERT_WITH_SCALE_CONV(Long,int,Short,short);
ODBCCONVERT_WITH_SCALE_CONV(Long,int,Long,int);
ODBCCONVERT_WITH_SCALE_CONV(Long,int,Float,float);
ODBCCONVERT_WITH_SCALE_CONV(Long,int,Double,double);
ODBCCONVERT_WITH_SCALE_CONV(Long,int,Bigint,QUAD);
ODBCCONVERT_CONV_TO_STRING(Long,int,10);
ODBCCONVERT_CONV_TO_STRINGW(Long,int,10);
ODBCCONVERT_CONVTAGNUMERIC(Long,int);

////////////////////////////////////////////////////////////////////////
// Float
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_CONVROUND(Float,float,TinyInt,char);
ODBCCONVERT_CONVROUND(Float,float,Short,short);
ODBCCONVERT_CONVROUND(Float,float,Long,int);
ODBCCONVERT_CONV(Float,float,Boolean,bool);
ODBCCONVERT_CONV(Float,float,Float,float);
ODBCCONVERT_CONV(Float,float,Double,double);
ODBCCONVERT_CONVROUND(Float,float,Bigint,QUAD);

int OdbcConvert::convFloatToString(DescRecord * from, DescRecord * to)
{
	char * pointerTo = (char *)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointerTo );

	char text[128] = "";
	int len = 0;
	ConvertFloatToString<char>( *(float*)getAdressBindDataFrom((char*)from->dataPtr), text, (int)sizeof( text ), &len );

	if ( to->isIndicatorSqlDa )
		return setParamText( to, pointerTo, text, len );

	// All the digits, or the application is told what is missing
	return returnNumberText( text, len, to, pointerTo, indicatorTo, false );
}

int OdbcConvert::convFloatToStringW(DescRecord * from, DescRecord * to)
{
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointer );

	char text[128] = "";
	int len = 0;
	ConvertFloatToString<char>( *(float*)getAdressBindDataFrom((char*)from->dataPtr), text, (int)sizeof( text ), &len );

	return returnNumberText( text, len, to, pointer, indicatorTo, true );
}

////////////////////////////////////////////////////////////////////////
// Double
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_CONVROUND(Double,double,TinyInt,char);
ODBCCONVERT_CONVROUND(Double,double,Short,short);
ODBCCONVERT_CONVROUND(Double,double,Long,int);
ODBCCONVERT_CONV(Double,double,Boolean,bool);
ODBCCONVERT_CONV(Double,double,Float,float);
ODBCCONVERT_CONV(Double,double,Double,double);
ODBCCONVERT_CONVROUND(Double,double,Bigint,QUAD);

int OdbcConvert::convDoubleToTagNumeric(DescRecord * from, DescRecord * to)
{
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	QUAD *number = (QUAD*)( pointer + 3 );
	*number = (QUAD)(*(double*)getAdressBindDataFrom( (char*)from->dataPtr ) * (QUAD)listScale[from->scale] );

	if ( to->scale != from->scale )
	{
		if ( to->scale > from->scale )
			*number *= listScale[to->scale-from->scale];
		else /* if ( to->scale < from->scale )	*/
		{
			if ( to->scale )
			{
				QUAD round = 5 * listScale[from->scale - to->scale - 1];

				if ( *number > 0 )
					*number += round;
				else if ( *number < 0 )
					*number -= round;
			}
			*number /= listScale[from->scale - to->scale];
		}
	}

	*pointer++ = (char)to->precision;
	*pointer++ = (char)to->scale;

	if ( *number < 0 )
		*number = -*number,
		*pointer++ = 0;
	else
		*pointer++ = 1;

	*++number = 0;

	if ( indicatorTo && !to->isIndicatorSqlDa )
		setIndicatorPtr(indicatorTo, sizeof(tagSQL_NUMERIC_STRUCT), to);


	return SQL_SUCCESS;
}

int OdbcConvert::convDoubleToString(DescRecord * from, DescRecord * to)
{
	char * pointerTo = (char *)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointerTo );

	char text[128] = "";
	int len = 0;
	ConvertFloatToString<char>( *(double*)getAdressBindDataFrom((char*)from->dataPtr), text, (int)sizeof( text ), &len );

	if ( to->isIndicatorSqlDa )
		return setParamText( to, pointerTo, text, len );

	// All the digits, or the application is told what is missing
	return returnNumberText( text, len, to, pointerTo, indicatorTo, false );
}

int OdbcConvert::convDoubleToStringW(DescRecord * from, DescRecord * to)
{
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointer );

	char text[128] = "";
	int len = 0;
	ConvertFloatToString<char>( *(double*)getAdressBindDataFrom((char*)from->dataPtr), text, (int)sizeof( text ), &len );

	return returnNumberText( text, len, to, pointer, indicatorTo, true );
}

////////////////////////////////////////////////////////////////////////
// Bigint
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_BIGINT_CONV(Boolean,bool);
ODBCCONVERT_BIGINT_CONV(TinyInt,char);
ODBCCONVERT_BIGINT_CONV(Short,short);
ODBCCONVERT_BIGINT_CONV(Long,int);
ODBCCONVERT_BIGINT_CONV(Float,float);
ODBCCONVERT_BIGINT_CONV(Double,double);
ODBCCONVERT_WITH_SCALE_CONV(Bigint,QUAD,Float,float);
ODBCCONVERT_WITH_SCALE_CONV(Bigint,QUAD,Double,double);
ODBCCONVERT_BIGINT_CONV(Bigint,QUAD);
ODBCCONVERT_CONV_TO_BINARY(Bigint,QUAD,18);
ODBCCONVERT_CONV_TO_STRING(Bigint,QUAD,18);
ODBCCONVERT_CONV_TO_STRINGW(Bigint,QUAD,18);
ODBCCONVERT_CONVTAGNUMERIC(Bigint,QUAD);

////////////////////////////////////////////////////////////////////////
// Numeric,Decimal
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_CONV(Numeric,QUAD,Boolean,bool);
ODBCCONVERT_CONV(Numeric,QUAD,TinyInt,char);
ODBCCONVERT_CONV(Numeric,QUAD,Short,short);
ODBCCONVERT_CONV(Numeric,QUAD,Long,int);
ODBCCONVERT_CONV(Numeric,QUAD,Float,float);
ODBCCONVERT_CONV(Numeric,QUAD,Double,double);
ODBCCONVERT_CONV(Numeric,QUAD,Bigint,QUAD);

////////////////////////////////////////////////////////////////////////
// TagNumeric
////////////////////////////////////////////////////////////////////////

ODBCCONVERTTAG_NUMERIC_CONV(TinyInt,char);
ODBCCONVERTTAG_NUMERIC_CONV(Short,short);
ODBCCONVERTTAG_NUMERIC_CONV(Long,int);
ODBCCONVERTTAG_NUMERIC_CONV_FLOAT(Float,float);
ODBCCONVERTTAG_NUMERIC_CONV_FLOAT(Double,double);
ODBCCONVERTTAG_NUMERIC_CONV(Bigint,QUAD);
ODBCCONVERT_CONVTAGNUMERIC(Numeric,QUAD);

////////////////////////////////////////////////////////////////////////
#define ODBCCONVERT_TEMP_CONV(TYPE_FROM,TYPE_TO,C_TYPE_TO)										\
int OdbcConvert::conv##TYPE_FROM##To##TYPE_TO(DescRecord * from, DescRecord * to)				\
{																								\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);								\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL( pointer );															\
																								\
	if ( indicatorTo )																			\
		setIndicatorPtr(indicatorTo, 0, to);													\
																								\
	return SQL_SUCCESS;																			\
}																								\
																								\
////////////////////////////////////////////////////////////////////////
// Date
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_CONV(Date,int,Long,int);
ODBCCONVERT_CONV(Date,int,Float,float);
ODBCCONVERT_CONV(Date,int,Double,double);
ODBCCONVERT_CONV(Date,int,Bigint,QUAD);

int OdbcConvert::convDateToString(DescRecord * from, DescRecord * to)
{
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	SQLUSMALLINT mday, month;
	SQLSMALLINT year;

	// A parameter comes from the application as a DATE_STRUCT, a column from
	// Firebird as a day number.
	const bool isParam = to->isIndicatorSqlDa;
	SQLPOINTER source = getAdressBindDataFrom((char*)from->dataPtr);

	if ( isParam )
	{
		const tagDATE_STRUCT * tagDt = (tagDATE_STRUCT*)source;
		year = tagDt->year; month = tagDt->month; mday = tagDt->day;
	}
	else
		decode_sql_date(*(int*)source, mday, month, year);

	char text[64];
	int len;

	len = snprintf(text, sizeof(text), "%04d-%02d-%02d",year,month,mday);

	if ( isParam )
		return setParamText( to, pointer, text, len );

	return returnAsciiText( text, len, to, pointer, indicatorTo, false );
}

int OdbcConvert::convDateToStringW(DescRecord * from, DescRecord * to)
{
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointer );

	SQLUSMALLINT mday, month;
	SQLSMALLINT year;

	decode_sql_date(*(int*)getAdressBindDataFrom((char*)from->dataPtr), mday, month, year);

	char text[64];
	const int len = snprintf( text, sizeof( text ), "%04d-%02d-%02d", year, month, mday );
	return returnAsciiText( text, len, to, pointer, indicatorTo, true );
}

int OdbcConvert::convDateToTagDate(DescRecord * from, DescRecord * to)
{
	tagDATE_STRUCT * tagDt = (tagDATE_STRUCT*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( tagDt );

	decode_sql_date(*(int*)getAdressBindDataFrom((char*)from->dataPtr), tagDt->day, tagDt->month, tagDt->year);

	if ( indicatorTo && !to->isIndicatorSqlDa )
		setIndicatorPtr(indicatorTo, sizeof(tagDATE_STRUCT), to);

	return SQL_SUCCESS;
}

int OdbcConvert::convDateToBinary(DescRecord * from, DescRecord * to)
{
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	SQLUSMALLINT mday, month;
	SQLSMALLINT year;

	decode_sql_date(*(int*)getAdressBindDataFrom((char*)from->dataPtr), mday, month, year);
	int outlen = to->length;

	if ( outlen == sizeof(tagDATE_STRUCT) ) // tagDate
	{
		tagDATE_STRUCT *pt = (tagDATE_STRUCT*)pointer;
		pt->year = year;
		pt->day = mday;
		pt->month = month;
	}
	else if ( outlen == 4 ) // DOS date
	{
		shortDate *pt = (shortDate*)pointer;
		pt->year = year;
		pt->day = (char)mday;
		pt->month = (char)month;
	}
	else
	{
		tagDATE_STRUCT tagDt;
		tagDt.year = year;
		tagDt.day = mday;
		tagDt.month = month;
		memcpy( pointer, &tagDt, outlen );
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(outlen);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, outlen, to);

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferTagDateToDate(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	tagDATE_STRUCT * tagDt = (tagDATE_STRUCT*)getAdressBindDataFrom((char*)from->dataPtr);
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);

	*(int*)pointer = encode_sql_date ( tagDt->day, tagDt->month, tagDt->year );

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferTagDateToDateTime(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	tagDATE_STRUCT * tagDt = (tagDATE_STRUCT*)getAdressBindDataFrom((char*)from->dataPtr);
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);

	int nday = encode_sql_date ( tagDt->day, tagDt->month, tagDt->year );

	*(QUAD*)pointer = MAKEQUAD( nday, 0 );

	return SQL_SUCCESS;
}

// for use App from SqlDa
int OdbcConvert::convDateToTagTimestamp(DescRecord * from, DescRecord * to)
{
	tagTIMESTAMP_STRUCT * tagTs = (tagTIMESTAMP_STRUCT*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( tagTs );

	decode_sql_date(*(int*)getAdressBindDataFrom((char*)from->dataPtr), tagTs->day, tagTs->month, tagTs->year);
	tagTs->hour = tagTs->minute = tagTs->second = 0;
	tagTs->fraction = 0;

	if ( indicatorTo && !to->isIndicatorSqlDa )
		setIndicatorPtr(indicatorTo, sizeof(tagTIMESTAMP_STRUCT), to);

	return SQL_SUCCESS;
}

////////////////////////////////////////////////////////////////////////
// Time
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_CONV(Time,int,Long,int);
ODBCCONVERT_CONV(Time,int,Float,float);
ODBCCONVERT_CONV(Time,int,Double,double);
ODBCCONVERT_CONV(Time,int,Bigint,QUAD);

int OdbcConvert::convTimeToString(DescRecord * from, DescRecord * to)
{
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	SQLUSMALLINT hour, minute, second;
	int nnano = 0;

	// A parameter comes from the application as a TIME_STRUCT, a column from
	// Firebird as a number of 1/10000 seconds.
	const bool isParam = to->isIndicatorSqlDa;
	SQLPOINTER source = getAdressBindDataFrom((char*)from->dataPtr);

	if ( isParam )
	{
		const tagTIME_STRUCT * tagTm = (tagTIME_STRUCT*)source;
		hour = tagTm->hour; minute = tagTm->minute; second = tagTm->second;
	}
	else
	{
		int ntime = *(int*)source;
		nnano = ntime % ISC_TIME_SECONDS_PRECISION;
		decode_sql_time(ntime, hour, minute, second);
	}

	char text[64];
	int len;

	if ( nnano )
		len = snprintf(text, sizeof(text), "%02d:%02d:%02d.%04d",hour, minute, second, nnano);
	else
		len = snprintf(text, sizeof(text), "%02d:%02d:%02d",hour, minute, second);

	if ( isParam )
		return setParamText( to, pointer, text, len );

	return returnAsciiText( text, len, to, pointer, indicatorTo, false );
}

int OdbcConvert::convTimeToStringW(DescRecord * from, DescRecord * to)
{
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointer );

	SQLUSMALLINT hour, minute, second;
	const int ntime = *(int*)getAdressBindDataFrom((char*)from->dataPtr);
	const int nnano = ntime % ISC_TIME_SECONDS_PRECISION;

	decode_sql_time(ntime, hour, minute, second);

	char text[64];
	int len = snprintf( text, sizeof( text ), "%02d:%02d:%02d", hour, minute, second );
	if ( nnano )
		len += snprintf( text + len, sizeof( text ) - len, ".%04d", nnano );
	return returnAsciiText( text, len, to, pointer, indicatorTo, true );
}

int OdbcConvert::convTimeToTagTime(DescRecord * from, DescRecord * to)
{
	tagTIME_STRUCT * tagTm = (tagTIME_STRUCT*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( tagTm );

	decode_sql_time(*(int*)getAdressBindDataFrom((char*)from->dataPtr), tagTm->hour, tagTm->minute, tagTm->second);

	if ( indicatorTo && !to->isIndicatorSqlDa )
		setIndicatorPtr(indicatorTo, sizeof(tagTIME_STRUCT), to);

	return SQL_SUCCESS;
}

int OdbcConvert::convTimeToBinary(DescRecord * from, DescRecord * to)
{
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	SQLUSMALLINT hour, minute, second;
	int ntime = *(int*)getAdressBindDataFrom((char*)from->dataPtr);
	int nnano = ntime % ISC_TIME_SECONDS_PRECISION;

	decode_sql_time(ntime, hour, minute, second);

	int outlen = to->length;

	if ( outlen == sizeof(tagTIME_STRUCT) ) // tagTime
	{
		tagTIME_STRUCT *pt = (tagTIME_STRUCT*)pointer;
		pt->hour = hour;
		pt->minute = minute;
		pt->second = second;
	}
	else if ( outlen == 4 ) // DOS date
	{
		shortTime *pt = (shortTime*)pointer;
		pt->hour = (unsigned char)hour;
		pt->minute = (unsigned char)minute;
		pt->second = (unsigned char)second;
		if ( nnano ) nnano = (10000 + nnano) / 100 - 100;
		pt->hsecond = (unsigned char)nnano;
	}
	else
	{
		tagTIME_STRUCT tagTm;
		tagTm.hour = hour;
		tagTm.minute = minute;
		tagTm.second = second;
		memcpy( pointer, &tagTm, outlen );
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(outlen);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, outlen, to);

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferTagTimeToTime(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	tagTIME_STRUCT * tagTm = (tagTIME_STRUCT*)getAdressBindDataFrom((char*)from->dataPtr);
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);

	*(int*)pointer = encode_sql_time ( tagTm->hour, tagTm->minute, tagTm->second );

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferTagTimeToDateTime(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	tagTIME_STRUCT * tagTm = (tagTIME_STRUCT*)getAdressBindDataFrom((char*)from->dataPtr);
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);

	int ntime = encode_sql_time ( tagTm->hour, tagTm->minute, tagTm->second );
	int nday = encode_sql_date ( 1, 1, 100 ); // min validate date for server

	*(QUAD*)pointer = MAKEQUAD( nday, ntime );

	return SQL_SUCCESS;
}

// ODBC: a time that is read as a timestamp has the current date
static void setCurrentDate( tagTIMESTAMP_STRUCT * stamp )
{
	const time_t now = time( NULL );
	struct tm local = {};
#ifdef _WIN32
	localtime_s( &local, &now );
#else
	localtime_r( &now, &local );
#endif
	stamp->year = (SQLSMALLINT)( local.tm_year + 1900 );
	stamp->month = (SQLUSMALLINT)( local.tm_mon + 1 );
	stamp->day = (SQLUSMALLINT)local.tm_mday;
}

int OdbcConvert::convTimeToTagTimestamp(DescRecord * from, DescRecord * to)
{
	tagTIMESTAMP_STRUCT * tagTs = (tagTIMESTAMP_STRUCT*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( tagTs );

	int ntime = *(int*)getAdressBindDataFrom((char*)from->dataPtr);
	decode_sql_time(ntime, tagTs->hour, tagTs->minute, tagTs->second);
	setCurrentDate( tagTs );
	tagTs->fraction = (ntime % ISC_TIME_SECONDS_PRECISION) * STD_TIME_SECONDS_PRECISION;

	if ( indicatorTo && !to->isIndicatorSqlDa )
		setIndicatorPtr(indicatorTo, sizeof(tagTIMESTAMP_STRUCT), to);

	return SQL_SUCCESS;
}


////////////////////////////////////////////////////////////////////////
// DateTime
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_CONV(DateTime,QUAD,Double,double);
ODBCCONVERT_CONV(DateTime,QUAD,Bigint,QUAD);

int OdbcConvert::convDateTimeToString(DescRecord * from, DescRecord * to)
{
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	int nnano;
	SQLUSMALLINT mday, month;
	SQLSMALLINT year;
	SQLUSMALLINT hour, minute, second;

	// A parameter comes from the application as a TIMESTAMP_STRUCT, a column
	// from Firebird as a day number and a number of 1/10000 seconds.
	const bool isParam = to->isIndicatorSqlDa;
	SQLPOINTER source = getAdressBindDataFrom((char*)from->dataPtr);

	if ( isParam )
	{
		const tagTIMESTAMP_STRUCT * tagTs = (tagTIMESTAMP_STRUCT*)source;
		year = tagTs->year; month = tagTs->month; mday = tagTs->day;
		hour = tagTs->hour; minute = tagTs->minute; second = tagTs->second;
		nnano = tagTs->fraction / STD_TIME_SECONDS_PRECISION;
	}
	else
	{
		QUAD pointerFrom = *(QUAD*)source;
		int ntime = HI_LONG(pointerFrom);
		nnano = ntime % ISC_TIME_SECONDS_PRECISION;
		decode_sql_date(LO_LONG(pointerFrom), mday, month, year);
		decode_sql_time(ntime, hour, minute, second);
	}

	char text[64];
	int len;

	if ( nnano )
		len = snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d:%02d.%04d",year,month,mday,hour, minute, second, nnano);
	else
		len = snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d:%02d",year,month,mday,hour, minute, second);

	if ( isParam )
		return setParamText( to, pointer, text, len );

	return returnAsciiText( text, len, to, pointer, indicatorTo, false );
}

int OdbcConvert::convDateTimeToStringW(DescRecord * from, DescRecord * to)
{
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointer );

	const QUAD pointerFrom = *(QUAD*)getAdressBindDataFrom((char*)from->dataPtr);
	const int ntime = HI_LONG(pointerFrom);
	const int nnano = ntime % ISC_TIME_SECONDS_PRECISION;
	SQLUSMALLINT mday, month;
	SQLSMALLINT year;
	SQLUSMALLINT hour, minute, second;

	decode_sql_date(LO_LONG(pointerFrom), mday, month, year);
	decode_sql_time(ntime, hour, minute, second);

	char text[64];
	int len = snprintf( text, sizeof( text ), "%04d-%02d-%02d %02d:%02d:%02d", year, month, mday, hour, minute, second );
	if ( nnano )
		len += snprintf( text + len, sizeof( text ) - len, ".%04d", nnano );
	return returnAsciiText( text, len, to, pointer, indicatorTo, true );
}

int OdbcConvert::convDateTimeToTagDate(DescRecord * from, DescRecord * to)
{
	tagDATE_STRUCT * tagDt = (tagDATE_STRUCT*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( tagDt );

	int nday = LO_LONG ( *(QUAD*)getAdressBindDataFrom((char*)from->dataPtr) );

	decode_sql_date(nday, tagDt->day, tagDt->month, tagDt->year);

	if ( indicatorTo && !to->isIndicatorSqlDa )
		setIndicatorPtr(indicatorTo, sizeof(tagDATE_STRUCT), to);

	if ( !to->isIndicatorSqlDa && HI_LONG(*(QUAD*)getAdressBindDataFrom((char*)from->dataPtr)) )
		return fractionLost(to);

	return SQL_SUCCESS;
}

int OdbcConvert::convDateTimeToTagTime(DescRecord * from, DescRecord * to)
{
	tagTIME_STRUCT * tagTm = (tagTIME_STRUCT*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( tagTm );

	int ntime = HI_LONG ( *(QUAD*)getAdressBindDataFrom((char*)from->dataPtr) );

	decode_sql_time(ntime, tagTm->hour, tagTm->minute, tagTm->second);

	if ( indicatorTo && !to->isIndicatorSqlDa )
		setIndicatorPtr(indicatorTo, sizeof(tagTIME_STRUCT), to);

	return SQL_SUCCESS;
}

int OdbcConvert::convDateTimeToTagDateTime(DescRecord * from, DescRecord * to)
{
	tagTIMESTAMP_STRUCT * tagTs = (tagTIMESTAMP_STRUCT*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( tagTs );

	QUAD &number = *(QUAD*)getAdressBindDataFrom((char*)from->dataPtr);

	int nday = LO_LONG(number);
	int ntime = HI_LONG(number);

	if ( ntime < 0 ) 
		ntime = 0;

	decode_sql_date(nday, tagTs->day, tagTs->month, tagTs->year);
	decode_sql_time(ntime, tagTs->hour, tagTs->minute, tagTs->second);
	tagTs->fraction = (ntime % ISC_TIME_SECONDS_PRECISION) * STD_TIME_SECONDS_PRECISION;

	if ( indicatorTo && !to->isIndicatorSqlDa )
		setIndicatorPtr(indicatorTo, sizeof(tagTIMESTAMP_STRUCT), to);

	return SQL_SUCCESS;
}

int OdbcConvert::convDateTimeToBinary(DescRecord * from, DescRecord * to)
{
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	QUAD &number = *(QUAD*)getAdressBindDataFrom((char*)from->dataPtr);

	int nday = LO_LONG(number);
	int ntime = HI_LONG(number);
	int outlen = to->length;

	if ( outlen == sizeof(tagTIMESTAMP_STRUCT) ) // tagTimestamp
	{
		tagTIMESTAMP_STRUCT * tagTs = (tagTIMESTAMP_STRUCT*)pointer;
		decode_sql_date(nday, tagTs->day, tagTs->month, tagTs->year);
		decode_sql_time(ntime, tagTs->hour, tagTs->minute, tagTs->second);
		tagTs->fraction = (ntime % ISC_TIME_SECONDS_PRECISION) * STD_TIME_SECONDS_PRECISION;
	}
	else if ( outlen == 8 ) // DOS date/time
	{
		tagTIMESTAMP_STRUCT tagTs;

		decode_sql_date(nday, tagTs.day, tagTs.month, tagTs.year);
		decode_sql_time(ntime, tagTs.hour, tagTs.minute, tagTs.second);
		tagTs.fraction = (ntime % ISC_TIME_SECONDS_PRECISION);

		if ( tagTs.fraction ) 
			tagTs.fraction = (10000 + tagTs.fraction) / 100 - 100;

		shortDate *ptd = (shortDate*)pointer;
		ptd->year = tagTs.year;
		ptd->day = (char)tagTs.day;
		ptd->month = (char)tagTs.month;

		shortTime *ptt = (shortTime*)(pointer + 4);
		ptt->hour = (unsigned char)tagTs.hour;
		ptt->minute = (unsigned char)tagTs.minute;
		ptt->second = (unsigned char)tagTs.second;
		ptt->hsecond = (unsigned char)tagTs.fraction;
	}
	else
	{
		tagTIMESTAMP_STRUCT tagTs;

		decode_sql_date(nday, tagTs.day, tagTs.month, tagTs.year);
		decode_sql_time(ntime, tagTs.hour, tagTs.minute, tagTs.second);
		tagTs.fraction = (ntime % ISC_TIME_SECONDS_PRECISION) * STD_TIME_SECONDS_PRECISION;
		memcpy( pointer, &tagTs, outlen );
	}

	if ( indicatorTo && !to->isIndicatorSqlDa )
		setIndicatorPtr(indicatorTo, sizeof(tagTIMESTAMP_STRUCT), to);

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferTagDateTimeToDate(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	tagTIMESTAMP_STRUCT * tagTs = (tagTIMESTAMP_STRUCT*)getAdressBindDataFrom((char*)from->dataPtr);
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);

	*(int*)pointer = encode_sql_date ( tagTs->day, tagTs->month, tagTs->year );

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferTagDateTimeToTime(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	tagTIMESTAMP_STRUCT * tagTs = (tagTIMESTAMP_STRUCT*)getAdressBindDataFrom((char*)from->dataPtr);
	int &ntime = *(int*)getAdressBindDataTo((char*)to->dataPtr);

	ntime = encode_sql_time ( tagTs->hour, tagTs->minute, tagTs->second );
	ntime += tagTs->fraction / STD_TIME_SECONDS_PRECISION;

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferTagDateTimeToDateTime(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	tagTIMESTAMP_STRUCT * tagTs = (tagTIMESTAMP_STRUCT*)getAdressBindDataFrom((char*)from->dataPtr);
	char* pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);

	int nday = encode_sql_date ( tagTs->day, tagTs->month, tagTs->year );
	int ntime = encode_sql_time ( tagTs->hour, tagTs->minute, tagTs->second );

	ntime += tagTs->fraction / STD_TIME_SECONDS_PRECISION;

	*(QUAD*)pointer = MAKEQUAD( nday, ntime );

	return SQL_SUCCESS;
}

////////////////////////////////////////////////////////////////////////
// Blob
////////////////////////////////////////////////////////////////////////

ODBCCONVERT_BLOB_CONV(TinyInt,char);
ODBCCONVERT_BLOB_CONV(Short,short);
ODBCCONVERT_BLOB_CONV(Long,int);
ODBCCONVERT_BLOB_CONV(Float,float);
ODBCCONVERT_BLOB_CONV(Double,double);
ODBCCONVERT_BLOB_CONV(Bigint,QUAD);

int OdbcConvert::convBlobToBlob(DescRecord * from, DescRecord * to)
{
	SQLRETURN ret = SQL_SUCCESS;
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	char * ptBlob = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	Blob *& blob = from->dataBlobPtr;
	int dataRemaining = 0;

	if ( blob )
	{
		bool directOpen = false;
		bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

		if ( !fetched )
		{ // attach new blob
			from->dataOffset = 0;
			from->startedReturnSQLData = false;
			if ( !fetched || blob->getOffset() )
			{
				if ( parentStmt->isStaticCursor() )
					blob->attach ( ptBlob, parentStmt->isStaticCursor(), false );
				else if ( blob->isArray() || !statusReturnData )
					blob->bind ( *parentStmt, ptBlob );
				else
				{
					blob->directOpenBlob ( ptBlob );
					directOpen = true;
				}
			}
			from->currentFetched = parentStmt->getCurrentFetched();
		}

		dataRemaining = blob->length() - from->dataOffset;

		if ( !to->length )
			;
		else if (!dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData)
		{
			from->dataOffset = 0;
			ret = SQL_NO_DATA;
		}
		else
		{
			from->startedReturnSQLData = true;
			int len = MIN(dataRemaining, MAX(0, (int)to->length));
			int lenRead;
			 
			if ( pointer )
			{
				if ( len > 0 ) 
				{
					if ( blob->isArray() )
						blob->getBinary (from->dataOffset, len, pointer);
					else if ( directOpen )
						blob->directFetchBlob((char*)pointer, len, lenRead);
					else 
						blob->getBytes (from->dataOffset, len, pointer);
				}

				if ( !statusReturnData )
					from->dataOffset += len;

				if ( len && len < dataRemaining )
				{
					OdbcError *error = parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
					ret = SQL_SUCCESS_WITH_INFO;
				}
			}
		}

		if ( directOpen )
			blob->directCloseBlob();
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(dataRemaining);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, dataRemaining, to);

	return ret;
}

int OdbcConvert::convBlobToBinary(DescRecord * from, DescRecord * to)
{
	SQLRETURN ret = SQL_SUCCESS;
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	char * ptBlob = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	Blob *& blob = from->dataBlobPtr;
	int dataRemaining = 0;

	if ( blob )
	{
		bool directOpen = false;
		bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

		if ( !fetched )
		{ // attach new blob
			from->dataOffset = 0;
			from->startedReturnSQLData = false;
			if ( !fetched || blob->getOffset() )
			{
				if ( parentStmt->isStaticCursor() )
					blob->attach ( ptBlob, parentStmt->isStaticCursor(), false );
				else if ( blob->isArray() || !statusReturnData )
					blob->bind ( *parentStmt, ptBlob );
				else
				{
					blob->directOpenBlob ( ptBlob );
					directOpen = true;
				}
			}
			from->currentFetched = parentStmt->getCurrentFetched();
		}

		dataRemaining = blob->length() - from->dataOffset;

		if ( !to->length )
			;
		else if (!dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData)
		{
			from->dataOffset = 0;
			ret = SQL_NO_DATA;
		}
		else if ( pointer )
		{
			from->startedReturnSQLData = true;
			int len = MIN(dataRemaining, MAX(0, (int)to->length-1)>>1);
			int lenRead;
		 
			if ( len > 0 ) 
			{
				if ( directOpen )
					blob->directFetchBlob((char*)pointer, len, lenRead);
				else
					blob->getBinary (from->dataOffset, len, pointer);
			}

			if ( !statusReturnData )
				from->dataOffset += len;

			if ( len && len < dataRemaining )
			{
				OdbcError *error = parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
				ret = SQL_SUCCESS_WITH_INFO;
			}
		}

		if ( directOpen )
			blob->directCloseBlob();
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(dataRemaining);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, dataRemaining, to);

	return ret;
}

int OdbcConvert::convBlobToString(DescRecord * from, DescRecord * to)
{
	SQLRETURN ret = SQL_SUCCESS;
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );

	char * ptBlob = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	Blob *& blob = from->dataBlobPtr;
	int dataRemaining = 0;

	if ( blob )
	{
		bool directOpen = false;
		bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

		if ( !fetched )
		{ // attach new blob
			from->dataOffset = 0;
			from->startedReturnSQLData = false;
			if ( !fetched || blob->getOffset() )
			{
				if ( parentStmt->isStaticCursor() )
					blob->attach ( ptBlob, parentStmt->isStaticCursor(), false );
				else if ( blob->isArray() || !statusReturnData )
					blob->bind ( *parentStmt, ptBlob );
				else
				{
					blob->directOpenBlob ( ptBlob );
					directOpen = true;
				}
			}
			from->currentFetched = parentStmt->getCurrentFetched();
		}

		int length;

		if ( blob->isArray() )
			length = ((BinaryBlob*)blob)->getLength();
		else
		{
			length = blob->length();
			
			if ( blob->isBlob() )
				length *= 2;
		}

		dataRemaining = length - from->dataOffset;

		if ( !to->length )
			;
		else if (!dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData)
		{
			from->dataOffset = 0;
			ret = SQL_NO_DATA;
		}
		else
		{
			from->startedReturnSQLData = true;
			int len = MIN(dataRemaining, MAX(0, (int)to->length-1));
			int lenRead;
			 
			if ( pointer )
			{
				if ( len > 0 ) 
				{
					if ( !directOpen )
					{
						if ( blob->isBlob() )
							blob->getHexString (from->dataOffset/2, len/2, pointer);
						else
							blob->getBytes (from->dataOffset, len, pointer);
					}
					else
					{
						if ( blob->isBlob() )
							blob->directGetSegmentToHexStr((char*)pointer, len/2, lenRead);
						else
							blob->directFetchBlob((char*)pointer, len, lenRead);
					}
				}
				((char*) (pointer)) [len] = 0;

				if ( !statusReturnData )
					from->dataOffset += len;

				if ( len && len < dataRemaining )
				{
					OdbcError *error = parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
					ret = SQL_SUCCESS_WITH_INFO;
				}
			}
		}

		if ( directOpen )
			blob->directCloseBlob();
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(dataRemaining);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, dataRemaining, to);

	return ret;
}

int OdbcConvert::convBlobToStringW( DescRecord * from, DescRecord * to )
{
	SQLRETURN ret = SQL_SUCCESS;
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointer );

	char * ptBlob = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	Blob *& blob = from->dataBlobPtr;
	int dataRemaining = 0;

	if ( blob )
	{
		bool directOpen = false;
		bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

		if ( !fetched )
		{ // attach new blob
			from->dataOffset = 0;
			from->startedReturnSQLData = false;
			from->freeLocalDataPtr();
			if ( !fetched || blob->getOffset() )
			{
				if ( parentStmt->isStaticCursor() )
					blob->attach ( ptBlob, parentStmt->isStaticCursor(), false );
				else if ( blob->isArray() || !statusReturnData )
					blob->bind ( *parentStmt, ptBlob );
				else
				{
					blob->directOpenBlob ( ptBlob );
					directOpen = true;
				}
			}
			from->currentFetched = parentStmt->getCurrentFetched();
		}

		if ( !blob->isBlob() )
		{
			if ( !from->isLocalDataPtr )
			{
				// The number of characters is not known in advance, so all of the
				// text is read and converted at once.
				int length = blob->isArray() ? ((BinaryBlob*)blob)->getLength() : blob->length();
				std::vector<char> bytes( length + 1 );

				if ( !directOpen )
					blob->getBytes( 0, length, bytes.data() );
				else
				{
					int lenRead = 0;
					blob->directFetchBlob( bytes.data(), length, lenRead );
					length = lenRead;
				}

				WideBuffer * buffer = WideBuffer::allocate( from, length );
				buffer->length = (int)from->codec.toWide( bytes.data(), length, buffer->text() );
			}

			if ( directOpen )
				blob->directCloseBlob();

			return returnWideText( from, to, WideBuffer::of( from ), (WideChar*)pointer, indicatorTo, fetched, statusReturnData );
		}

		// Binary data is returned as hexadecimal digits
		dataRemaining = blob->length() * 2 - from->dataOffset;

		if ( !to->length )
			;
		else if (!dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData)
		{
			from->dataOffset = 0;
			ret = SQL_NO_DATA;
		}
		else
		{
			from->startedReturnSQLData = true;
			int len = MIN(dataRemaining, MAX(0, to->length / (int)sizeof(WideChar) - 1));
			len &= ~1;  // we can only return an even number

			if ( pointer && to->length >= (int)sizeof(WideChar) )
			{
				if ( len > 0 )
				{
					std::vector<char> digits( len + 1 );

					if ( !directOpen )
						blob->getHexString( from->dataOffset / 2, len / 2, digits.data() );
					else
					{
						int lenRead = 0;
						blob->directGetSegmentToHexStr( digits.data(), len / 2, lenRead );
						len = lenRead;
					}

					for ( int i = 0; i < len; ++i )
						((WideChar*)pointer)[i] = (unsigned char)digits[i];
				}

				((WideChar*)pointer)[len] = 0;

				if ( !statusReturnData )
					from->dataOffset += len;

				if ( len && len < dataRemaining )
				{
					parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
					ret = SQL_SUCCESS_WITH_INFO;
				}
			}
		}

		if ( directOpen )
			blob->directCloseBlob();
	}

	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, dataRemaining * sizeof(WideChar), to);

	return ret;
}

// An empty value is an empty BLOB. Arrays have no empty value, they stay NULL.
static bool isEmptyBlobValue( const DescRecord * to, int length )
{
	return length == 0 && to->dataBlobPtr && !to->dataBlobPtr->isArray();
}

int OdbcConvert::convBinaryToBlob(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);

	SQLRETURN ret = SQL_SUCCESS;
	int len;

	GET_LEN_FROM_OCTETLENGTHPTR;

	len = MIN( len, (int)MAX(0, (int)to->length));

	if ( len > 0 || isEmptyBlobValue( to, len ) )
	{
		Blob *& blob = to->dataBlobPtr;
		
		if ( blob->isArray() )
		{
			blob->clear();
			blob->putLongSegment (len, pointerFrom);
			blob->writeBlob( pointerTo );
		}
		else
		{
			blob->directCreateBlob( pointerTo );
			if ( len > 0 )
				blob->directWriteBlob( pointerFrom, len );
			blob->directCloseBlob();
		}
	}
	else
		setIndicatorPtr(indicatorTo, SQL_NULL_DATA, to);

	return ret;
}

////////////////////////////////////////////////////////////////////////
// String
////////////////////////////////////////////////////////////////////////

// The text of a CHAR column, which has no terminating NUL, or of a VARCHAR column.
// Columns with a character set are read here as they are stored, not as UTF-16.
#define OFFSET_STRING  0
#define CALC_LEN_STRING  getTextLength( p, (int)from->length * getTextMultiple( from ) )

static inline int getTextMultiple( DescRecord * record )
{
	return record->headSqlVarPtr ? record->headSqlVarPtr->getSqlMultiple() : 1;
}

// The number of bytes that belong to the value of a CHAR column. The server fills up
// the bytes for the longest possible text with spaces, but the value only has as many
// characters as the column.
static int getCharLength( DescRecord * from, const char * text )
{
	int bytes = (int)from->length * getTextMultiple( from );
	if ( bytes > from->length )
	{
		int excess = (int)from->codec.countCharacters( text, bytes ) - (int)from->length;
		for ( ; excess > 0 && text[bytes - 1] == ' '; --excess )
			--bytes;
	}
	return bytes;
}

static inline int getTextLength( const char * text, int maxLength )
{
	const void * end = maxLength > 0 ? memchr( text, 0, maxLength ) : NULL;
	return end ? (int)( (const char*)end - text ) : maxLength;
}

#define ODBCCONVERT_CONV_STRING_TO(TYPE_FROM,TYPE_TO,C_TYPE_TO)									\
int OdbcConvert::conv##TYPE_FROM##To##TYPE_TO(DescRecord * from, DescRecord * to)				\
{																								\
	SQLPOINTER pointer = getAdressBindDataTo((char*)to->dataPtr);								\
	SQLLEN *indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);						\
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);				\
																								\
	ODBCCONVERT_CHECKNULL_COMMON(C_TYPE_TO);													\
																								\
	const char *p = (const char*)getAdressBindDataFrom((char*)from->dataPtr + OFFSET_STRING);	\
	/* Data from the server is in the connection charset; only application data can be wide */	\
	if ( from->isIndicatorSqlDa )																\
		return textToNumber(to, (C_TYPE_TO*)pointer, p, CALC_LEN_STRING);						\
																								\
	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);				\
	const SQLLEN octets = octetLengthPtr ? *octetLengthPtr : SQL_NTS;							\
	if ( from->conciseType == SQL_C_WCHAR )														\
	{																							\
		const SQLWCHAR *wide = (const SQLWCHAR*)p;												\
		return textToNumber(to, (C_TYPE_TO*)pointer, wide,										\
					octets == SQL_NTS ? wideLength((const WideChar*)wide) : (size_t)octets / sizeof(SQLWCHAR));	\
	}																							\
	return textToNumber(to, (C_TYPE_TO*)pointer, p,												\
						octets == SQL_NTS ? strlen(p) : (size_t)octets);						\
}																								\


// Parses [spaces][+-]digits[.digits][e[+-]digits][spaces] and stores the value
// in the target type, truncating any fraction an integer cannot hold.
template<class Target, class Unit>
int OdbcConvert::textToNumber(DescRecord* to, Target* target, const Unit* text, size_t length)
{
	auto invalid = [this]() { return parentStmt->sqlReturn(SQL_ERROR, "22018", "Invalid character value for cast specification"); };
	auto outOfRange = [this]() { return parentStmt->sqlReturn(SQL_ERROR, "22003", "Numeric value out of range"); };
	auto isSpace = [](Unit c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == 0; };
	auto isDigit = [](Unit c) { return c >= '0' && c <= '9'; };

	const Unit* p = text;
	const Unit* end = text + length;
	while (p < end && isSpace(*p)) ++p;
	while (end > p && isSpace(end[-1])) --end;

	// Blank text is zero, as programs with empty fields expect
	if (p == end)
	{
		memset(target, 0, sizeof(Target));
		return SQL_SUCCESS;
	}

	bool negative = false;
	if (p < end && (*p == '+' || *p == '-'))
		negative = *p++ == '-';

	const UQUAD limit = (std::numeric_limits<UQUAD>::max)();
	UQUAD mantissa = 0;
	int exponent = 0;
	int digits = 0;
	int dropped = 0;
	bool fraction = false;
	for (; p < end; ++p)
	{
		if (isDigit(*p))
		{
			const unsigned int digit = (unsigned int)(*p - '0');
			++digits;
			if (mantissa <= (limit - digit) / 10)
			{
				mantissa = mantissa * 10 + digit;
				if (fraction) --exponent;
			}
			else if (!fraction)
				++exponent, ++dropped;	// beyond the precision of 64 bits
		}
		else if (*p == '.' && !fraction)
			fraction = true;
		else
			break;
	}
	if (!digits)
		return invalid();

	if (p < end && (*p == 'e' || *p == 'E'))
	{
		++p;
		bool negativeExponent = false;
		if (p < end && (*p == '+' || *p == '-'))
			negativeExponent = *p++ == '-';
		if (p >= end || !isDigit(*p))
			return invalid();
		int value = 0;
		for (; p < end && isDigit(*p); ++p)
			if (value < 100000) value = value * 10 + (int)(*p - '0');
		exponent += negativeExponent ? -value : value;
	}
	if (p != end)
		return invalid();

	exponent -= to->scale;

	if constexpr (std::is_floating_point<Target>::value)
	{
		double value = (double)mantissa;
		if (mantissa && exponent > 0)
			value *= std::pow(10.0, exponent);
		else if (mantissa && exponent < 0)
			value /= std::pow(10.0, -exponent);
		if (!(value <= (double)(std::numeric_limits<Target>::max)()))
			return outOfRange();
		*target = (Target)(negative ? -value : value);
	}
	else
	{
		// A dropped integer digit that the scale does not shift out means overflow.
		if (dropped && exponent >= dropped)
			return outOfRange();
		bool exact = true;
		for (; exponent < 0 && mantissa; ++exponent)
		{
			exact = exact && mantissa % 10 == 0;
			mantissa /= 10;
		}
		for (; exponent > 0 && mantissa; --exponent)
		{
			if (mantissa > limit / 10)
				return outOfRange();
			mantissa *= 10;
		}
		const bool isUnsigned = !to->isIndicatorSqlDa &&
			(to->conciseType == SQL_C_UTINYINT || to->conciseType == SQL_C_USHORT ||
			 to->conciseType == SQL_C_ULONG || to->conciseType == SQL_C_UBIGINT);
		const UQUAD signBit = (UQUAD)1 << (sizeof(Target) * 8 - 1);
		const UQUAD highest = isUnsigned ? signBit - 1 + signBit : signBit - 1;
		const UQUAD lowest = isUnsigned ? 0 : signBit;		// magnitude of the minimum
		if (mantissa > (negative ? lowest : highest))
			return outOfRange();
		const UQUAD bits = negative ? (UQUAD)0 - mantissa : mantissa;
		memcpy(target, &bits, sizeof(Target));		// little-endian low bytes
		if (!exact)
			return fractionLost(to);
	}
	return SQL_SUCCESS;
}

ODBCCONVERT_CONV_STRING_TO(String,TinyInt,char);
ODBCCONVERT_CONV_STRING_TO(String,Short,short);
ODBCCONVERT_CONV_STRING_TO(String,Long,int);
ODBCCONVERT_CONV_STRING_TO(String,Float,float);
ODBCCONVERT_CONV_STRING_TO(String,Double,double);
ODBCCONVERT_CONV_STRING_TO(String,Bigint,QUAD);
ODBCCONVERT_CONV_STRING_TO(StringW,TinyInt,char);
ODBCCONVERT_CONV_STRING_TO(StringW,Short,short);
ODBCCONVERT_CONV_STRING_TO(StringW,Long,int);
ODBCCONVERT_CONV_STRING_TO(StringW,Float,float);
ODBCCONVERT_CONV_STRING_TO(StringW,Double,double);
ODBCCONVERT_CONV_STRING_TO(StringW,Bigint,QUAD);

int OdbcConvert::convStringToString(DescRecord * from, DescRecord * to)
{
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointerTo );

	bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

	if ( !fetched )
	{ // new row read
		from->dataOffset = 0;
		from->startedReturnSQLData = false;
		from->currentFetched = parentStmt->getCurrentFetched();
	}

	SQLRETURN ret = SQL_SUCCESS;
	int length = getCharLength( from, pointerFrom );
	int dataRemaining = length - from->dataOffset;

	if ( !to->length )
		length = dataRemaining;
	else if (!dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData)
	{
		from->dataOffset = 0;
		ret = SQL_NO_DATA;
	}
	else
	{
		from->startedReturnSQLData = true;
		int len = MIN(dataRemaining, MAX(0, (int)to->length-1));
		 
		if ( !pointerTo )
			length = dataRemaining;
		else
		{
			if( len > 0 )
				memcpy ( pointerTo, pointerFrom + from->dataOffset, len );

			pointerTo[ len ] = '\0';

			if ( !statusReturnData )
				from->dataOffset += len;

			if ( len && len < dataRemaining )
			{
				OdbcError *error = parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
				ret = SQL_SUCCESS_WITH_INFO;
			}
				
			length = dataRemaining;
		}
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(length);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, length, to);

	return ret;
}

int OdbcConvert::convStringToStringW(DescRecord * from, DescRecord * to)
{
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	WideChar * pointerTo = (WideChar*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointerTo );

	const bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

	if ( !fetched )
	{ // new row read
		from->dataOffset = 0;
		from->startedReturnSQLData = false;
		from->currentFetched = parentStmt->getCurrentFetched();

		const int bytes = getCharLength( from, pointerFrom );
		WideBuffer * buffer = WideBuffer::allocate( to, bytes );
		buffer->length = (int)from->codec.toWide( pointerFrom, bytes, buffer->text() );
	}

	return returnWideText( from, to, WideBuffer::of( to ), pointerTo, indicatorTo, fetched, false );
}

// for use App to SqlDa
int OdbcConvert::convStringToVarString(DescRecord * from, DescRecord * to)
{	
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);

	SQLRETURN ret = SQL_SUCCESS;
	unsigned short &lenVar = *(unsigned short*)pointerTo;
	int len;

	GET_LEN_FROM_OCTETLENGTHPTR;

	lenVar = MIN( len, (int)MAX(0, (int)to->length));

	if( lenVar > 0 )
		memcpy ( pointerTo+2, pointerFrom, lenVar);

	if (lenVar && (int)lenVar > (int)to->length)
	{
		OdbcError *error = parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
//		if (error)
//			error->setColumnNumber (column, rowNumber);
		ret = SQL_SUCCESS_WITH_INFO;
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(lenVar);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, lenVar, to); /* attention here */

	return ret;
}

// for use App to SqlDa
int OdbcConvert::convStringToBlob(DescRecord * from, DescRecord * to)
{	
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);

	SQLRETURN ret = SQL_SUCCESS;
	int len;

	GET_LEN_FROM_OCTETLENGTHPTR;

	len = MIN( len, (int)MAX(0, (int)to->length));

	if ( len > 0 || isEmptyBlobValue( to, len ) )
		to->dataBlobPtr->writeStringHexToBlob(pointerTo, pointerFrom, len);
	else		
		setIndicatorPtr(indicatorTo, SQL_NULL_DATA, to);

	return ret;
}

// for use App to SqlDa
int OdbcConvert::convStringWToBlob(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	const WideChar * pointerFrom = (WideChar*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);

	const int len = getWideLength( pointerFrom, octetLengthPtr );
	std::vector<char> text( len * WideCodec::MAX_BYTES_PER_UNIT + 1 );
	bool lossy = false;
	const int bytes = (int)to->codec.fromWide( pointerFrom, len, text.data(),
								MIN( text.size() - 1, (size_t)MAX( 0, (int)to->length ) ), &lossy );
	if ( lossy )
		return postCharacterError();

	if ( bytes > 0 || isEmptyBlobValue( to, bytes ) )
		to->dataBlobPtr->writeStringHexToBlob( pointerTo, text.data(), bytes );
	else
		setIndicatorPtr( indicatorTo, SQL_NULL_DATA, to );

	return SQL_SUCCESS;
}

int OdbcConvert::postCharacterError()
{
	parentStmt->postError( new OdbcError( 0, "22018",
		"The text has characters that do not exist in the character set of the parameter" ) );
	return SQL_ERROR;
}

// for use App to SqlDa
int OdbcConvert::convStreamHexStringToBlob(DescRecord * from, DescRecord * to)
{	
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	Blob * blob = from->dataBlobPtr;

	if ( blob->isBlob() )
		blob->writeStreamHexToBlob( pointerTo );
	else
		blob->writeBlob( pointerTo );

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::convStreamToBlob(DescRecord * from, DescRecord * to)
{	
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	from->dataBlobPtr->writeBlob( pointerTo );

	return SQL_SUCCESS;
}

int OdbcConvert::convStringToBinary(DescRecord * from, DescRecord * to)
{
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointerTo );

	bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

	if ( !fetched )
	{ // new row read
		from->dataOffset = 0;
		from->startedReturnSQLData = false;
		from->currentFetched = parentStmt->getCurrentFetched();
	}

	SQLRETURN ret = SQL_SUCCESS;
	int length = getCharLength( from, pointerFrom );
	int dataRemaining = length - from->dataOffset;

	if ( !to->length )
		length = dataRemaining;
	else if (!dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData)
	{
		from->dataOffset = 0;
		ret = SQL_NO_DATA;
	}
	else
	{
		from->startedReturnSQLData = true;
		int len = MIN(dataRemaining, MAX(0, (int)to->length));
		 
		if ( !pointerTo )
			length = dataRemaining;
		else
		{
			if( len > 0 )
				memcpy ( pointerTo, pointerFrom + from->dataOffset, len );

			if ( !statusReturnData )
				from->dataOffset += len;

			if ( len && len < dataRemaining )
			{
				OdbcError *error = parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
				ret = SQL_SUCCESS_WITH_INFO;
			}
				
			length = dataRemaining;
		}
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(length);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, length, to);

	return ret;
}

// for use App to SqlDa
int OdbcConvert::transferStringToTinyInt(DescRecord * from, DescRecord * to)
{
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	to->headSqlVarPtr->setSqlLen( 1 );

	char * src = pointerFrom;
	char * org = src;

	if ( !from->data_at_exec )
		to->headSqlVarPtr->setSqlData( pointerFrom );
	else
	{
		if ( !to->isLocalDataPtr )
			to->allocateLocalDataPtr();

		to->headSqlVarPtr->setSqlData( to->localDataPtr );
		org = to->localDataPtr;
	}

	bool minus = false;
	int val = 0;

	if ( *src == '-' )
	{
		src++;
		minus = true;
	}
	
	while ( *src )
	{
		val *= 10;
		val += *src++ - '0';
	}

	if ( minus )
		*org = (char)-val;
	else
		*org = (char)val;

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferStringToDateTime(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);

	int len = 0;
	convertStringDateTimeToServerStringDateTime ( pointerFrom, len );

	if ( !len )
	{
		GET_LEN_FROM_OCTETLENGTHPTR;
		len = MIN( len, (int)MAX(0, (int)to->length));
	}

	if ( !from->data_at_exec )
	{
		to->headSqlVarPtr->setSqlLen( (short)len );
		to->headSqlVarPtr->setSqlData( pointerFrom );
	}
	else
	{
		if ( !to->isLocalDataPtr )
			to->allocateLocalDataPtr();

		memcpy(to->localDataPtr, pointerFrom, len);
		to->headSqlVarPtr->setSqlLen( (short)len );
		to->headSqlVarPtr->setSqlData( to->localDataPtr );
	}

	return SQL_SUCCESS;
}

int OdbcConvert::transferStringWToDateTime(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	const WideChar * pointerFrom = (WideChar*)getAdressBindDataFrom((char*)from->dataPtr);

	int len = getWideLength( pointerFrom, octetLengthPtr );
	if ( !len )
		return SQL_SUCCESS;

	// A copy, as the text of the application must stay as it is
	std::vector<char> text( len + 1 );
	for ( int i = 0; i < len; ++i )
		text[i] = pointerFrom[i] < 0x80 ? (char)pointerFrom[i] : '?';

	char * string = text.data();
	convertStringDateTimeToServerStringDateTime( string, len );
	if ( len <= 0 )
		return SQL_SUCCESS;

	to->allocateLocalDataPtr( len );
	memcpy( to->localDataPtr, string, len );
	to->headSqlVarPtr->setSqlLen( (short)len );
	to->headSqlVarPtr->setSqlData( to->localDataPtr );

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferStringToAllowedType(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);

	SQLINTEGER len;
	SQLRETURN ret = SQL_SUCCESS;

	GET_LEN_FROM_OCTETLENGTHPTR;

	if ( !from->data_at_exec )
	{
		const int fits = (int)to->codec.bytesOfCharacters( pointerFrom, MAX( 0, MIN( len, to->octetLength ) ), to->getMaxCharacters() );
		if ( len > fits )
		{
			parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
			ret = SQL_SUCCESS_WITH_INFO;
		}

		len = fits;
		to->headSqlVarPtr->setSqlLen( (short)len );
		to->headSqlVarPtr->setSqlData( pointerFrom );
	}
	else
	{
		if ( !to->isLocalDataPtr )
			to->allocateLocalDataPtr();

		// an execution without data-at-execution leaves the application's buffer here
		to->headSqlVarPtr->setSqlData( to->localDataPtr );

		// A piece can end within a character, so the characters of all pieces are counted
		const int bytes = MAX( 0, MIN( len, to->octetLength - (int)from->dataOffset ) );
		memcpy(to->localDataPtr + from->dataOffset, pointerFrom, bytes);
		const int total = (int)from->dataOffset + bytes;
		const int fits = (int)to->codec.bytesOfCharacters( to->localDataPtr, total, to->getMaxCharacters() );
		if ( bytes < len || fits < total )
		{
			parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
			ret = SQL_SUCCESS_WITH_INFO;
		}

		from->dataOffset = fits;
		to->headSqlVarPtr->setSqlLen( (short)from->dataOffset );
	}

	return ret;
}

// The bytes of the application for a CHAR or VARCHAR parameter, unchanged. Too many
// are refused, not cut. The server refuses what is not valid in the character set.
int OdbcConvert::transferBinaryToText(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	int len;

	GET_LEN_FROM_OCTETLENGTHPTR;

	const int dataOffset = from->data_at_exec ? (int)from->dataOffset : 0;	// pieces from SQLPutData

	bool tooLong = len < 0 || len > (int)to->octetLength - dataOffset;
	if ( !tooLong && !from->data_at_exec )
		tooLong = (int)to->codec.bytesOfCharacters( pointerFrom, len, to->getMaxCharacters() ) < len;

	if ( tooLong )
	{
		parentStmt->postError( new OdbcError( 0, "22001", "String data, right truncation" ) );
		return SQL_ERROR;
	}

	if ( !from->data_at_exec )
	{
		to->headSqlVarPtr->setSqlLen( (short)len );
		to->headSqlVarPtr->setSqlData( pointerFrom );
		return SQL_SUCCESS;
	}

	if ( !to->isLocalDataPtr )
		to->allocateLocalDataPtr();
	to->headSqlVarPtr->setSqlData( to->localDataPtr );

	memcpy( to->localDataPtr + dataOffset, pointerFrom, len );
	const int total = dataOffset + len;
	if ( (int)to->codec.bytesOfCharacters( to->localDataPtr, total, to->getMaxCharacters() ) < total )
	{
		parentStmt->postError( new OdbcError( 0, "22001", "String data, right truncation" ) );
		return SQL_ERROR;
	}

	from->dataOffset = total;
	to->headSqlVarPtr->setSqlLen( (short)from->dataOffset );

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferStringWToAllowedType(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	const WideChar * pointerFrom = (WideChar*)getAdressBindDataFrom((char*)from->dataPtr);

	SQLRETURN ret = SQL_SUCCESS;
	int len = getWideLength( pointerFrom, octetLengthPtr );

	std::vector<WideChar> piece;
	if ( from->data_at_exec )
	{
		from->joinPiece( pointerFrom, len, piece );
		pointerFrom = piece.data();
		len = (int)piece.size();
	}

	if ( !to->isLocalDataPtr )
		to->allocateLocalDataPtr();

	// an execution without data-at-execution leaves the application's buffer here
	to->headSqlVarPtr->setSqlData( to->localDataPtr );

	if ( from->dataOffset == 0 )
		to->dataOffset = 0;

	// The size of the parameter is a number of characters
	const int room = MAX( 0, to->getMaxCharacters() - (int)from->dataOffset );
	int used = 0, characters = 0;
	while ( used < len && characters < room )
	{
		used += used + 1 < len && isHighSurrogate( pointerFrom[used] ) && isLowSurrogate( pointerFrom[used + 1] ) ? 2 : 1;
		++characters;
	}

	if ( used < len )
	{
		parentStmt->postError( new OdbcError( 0, "01004", "Data truncated" ) );
		ret = SQL_SUCCESS_WITH_INFO;
	}

	bool lossy = false;
	const int bytes = (int)to->codec.fromWide( pointerFrom, used, to->localDataPtr + to->dataOffset,
								MAX( 0, (int)to->octetLength - (int)to->dataOffset ), &lossy );
	if ( lossy )
		return postCharacterError();

	if ( from->data_at_exec )
	{
		from->dataOffset += characters;
		to->dataOffset += bytes;
		to->headSqlVarPtr->setSqlLen( (short)to->dataOffset );
	}
	else
		to->headSqlVarPtr->setSqlLen( (short)bytes );

	return ret;
}

// for use App to SqlDa
int OdbcConvert::transferArrayStringToAllowedType(DescRecord * from, DescRecord * to)
{
	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	char * firstChar;
	int len;

	if ( !from->data_at_exec )
	{
		getFirstElementFromArrayString ( pointerFrom, firstChar, len);
		to->headSqlVarPtr->setSqlLen( (short)len );
		to->headSqlVarPtr->setSqlData( firstChar );
	}
	else
	{
		if ( !to->isLocalDataPtr )
			to->allocateLocalDataPtr();

		getFirstElementFromArrayString ( pointerFrom, firstChar, len);
		memcpy(to->localDataPtr, firstChar, len);
		to->headSqlVarPtr->setSqlLen( (short)len );
		to->headSqlVarPtr->setSqlData( to->localDataPtr );
	}

	return SQL_SUCCESS;
}

// for use App to SqlDa
int OdbcConvert::transferBinaryStringToAllowedType(DescRecord * from, DescRecord * to)
{
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);

	ODBCCONVERT_CHECKNULL_SQLDA;

	SQLLEN * octetLengthPtr = getAdressBindIndFrom((char*)from->octetLengthPtr);
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	int len;

	GET_LEN_FROM_OCTETLENGTHPTR;

	len >>= 1;
	len = MIN( len, (int)MAX(0, (int)to->length));

	if ( len )
	{
		if ( !to->isLocalDataPtr )
			to->allocateLocalDataPtr();

		to->headSqlVarPtr->setSqlLen( (short)len );

		char * dst = to->localDataPtr;
		char * src = pointerFrom;
		while ( len-- )
		{
			*dst++ = *src;
			src += 2;
		}

		to->headSqlVarPtr->setSqlData( to->localDataPtr );
	}

	return SQL_SUCCESS;
}

#undef OFFSET_STRING
#undef CALC_LEN_STRING
#define OFFSET_STRING  sizeof(short)
#define CALC_LEN_STRING  *(unsigned short*)( p - OFFSET_STRING )

ODBCCONVERT_CONV_STRING_TO(VarString,TinyInt,char);
ODBCCONVERT_CONV_STRING_TO(VarString,Short,short);
ODBCCONVERT_CONV_STRING_TO(VarString,Long,int);
ODBCCONVERT_CONV_STRING_TO(VarString,Float,float);
ODBCCONVERT_CONV_STRING_TO(VarString,Double,double);
ODBCCONVERT_CONV_STRING_TO(VarString,Bigint,QUAD);
ODBCCONVERT_CONV_STRING_TO(VarStringW,TinyInt,char);
ODBCCONVERT_CONV_STRING_TO(VarStringW,Short,short);
ODBCCONVERT_CONV_STRING_TO(VarStringW,Long,int);
ODBCCONVERT_CONV_STRING_TO(VarStringW,Float,float);
ODBCCONVERT_CONV_STRING_TO(VarStringW,Double,double);
ODBCCONVERT_CONV_STRING_TO(VarStringW,Bigint,QUAD);

int OdbcConvert::convVarStringToBinary(DescRecord * from, DescRecord * to)
{
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointerTo );

	bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

	if ( !fetched )
	{ // new row read
		from->dataOffset = 0;
		from->startedReturnSQLData = false;
		from->currentFetched = parentStmt->getCurrentFetched();
	}

	SQLRETURN ret = SQL_SUCCESS;
	int length = *(unsigned short*)pointerFrom;
	int dataRemaining = length - from->dataOffset;

	if ( !to->length )
		length = dataRemaining;
	else if (!dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData)
	{
		from->dataOffset = 0;
		ret = SQL_NO_DATA;
	}
	else
	{
		from->startedReturnSQLData = true;
		int len = MIN(dataRemaining, MAX(0, (int)to->length));
		 
		if ( !pointerTo )
			length = dataRemaining;
		else
		{
			pointerFrom += sizeof( short );
			if( len > 0 )
				memcpy ( pointerTo, pointerFrom + from->dataOffset, len );

			if ( !statusReturnData )
				from->dataOffset += len;

			if ( len && len < dataRemaining )
			{
				OdbcError *error = parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
				ret = SQL_SUCCESS_WITH_INFO;
			}
				
			length = dataRemaining;
		}
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(length);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, length, to);

	return ret;
}

// BINARY and VARBINARY columns are returned as hexadecimal digits, like a binary BLOB
template <typename C>
int OdbcConvert::returnHexText(DescRecord * from, DescRecord * to, C * pointer)
{
	const unsigned char * bytes = (unsigned char*)getAdressBindDataFrom((char*)from->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	const bool fetched = from->currentFetched == parentStmt->getCurrentFetched();
	int length;

	if ( from->type == JDBC_VARBINARY )
	{
		length = *(unsigned short*)bytes;
		bytes += sizeof( short );
	}
	else
		length = (int)from->length;

	if ( !fetched )
	{ // new row read
		from->dataOffset = 0;
		from->startedReturnSQLData = false;
		from->currentFetched = parentStmt->getCurrentFetched();
	}

	const int digits = length * 2 - from->dataOffset;
	SQLRETURN ret = SQL_SUCCESS;

	if ( to->length < (int)sizeof( C ) )
		;	// only asks for the length
	else if ( !digits && ( from->dataOffset || fetched ) && from->startedReturnSQLData )
	{
		from->dataOffset = 0;
		return SQL_NO_DATA;
	}
	else
	{
		static const char HEX[] = "0123456789ABCDEF";
		const int room = ( (int)( to->length / sizeof( C ) ) - 1 ) / 2 * 2;	// for whole bytes
		const int len = MIN( digits, room );

		from->startedReturnSQLData = true;
		bytes += from->dataOffset / 2;
		for ( int i = 0; i < len; i += 2, ++bytes )
		{
			pointer[i] = HEX[*bytes >> 4];
			pointer[i + 1] = HEX[*bytes & 15];
		}
		pointer[len] = 0;

		if ( !statusReturnData )
			from->dataOffset += len;

		if ( len < digits )
		{
			parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
			ret = SQL_SUCCESS_WITH_INFO;
		}
	}

	if ( indicatorTo )
		setIndicatorPtr( indicatorTo, digits * (SQLLEN)sizeof( C ), to );

	return ret;
}

int OdbcConvert::convOctetsToString(DescRecord * from, DescRecord * to)
{
	char * pointer = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointer );
	return returnHexText( from, to, pointer );
}

int OdbcConvert::convOctetsToStringW(DescRecord * from, DescRecord * to)
{
	WideChar * pointer = (WideChar*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointer );
	return returnHexText( from, to, pointer );
}

int OdbcConvert::convVarStringToString(DescRecord * from, DescRecord * to)
{
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointerTo );

	bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

	if ( !fetched )
	{ // new row read
		from->dataOffset = 0;
		from->startedReturnSQLData = false;
		from->currentFetched = parentStmt->getCurrentFetched();
	}

	SQLRETURN ret = SQL_SUCCESS;
	int length = *(unsigned short*)pointerFrom;
	int dataRemaining = length - from->dataOffset;

	if ( !to->length )
		length = dataRemaining;
	else if (!dataRemaining && ( from->dataOffset || fetched ) && from->startedReturnSQLData)
	{
		from->dataOffset = 0;
		ret = SQL_NO_DATA;
	}
	else
	{
		from->startedReturnSQLData = true;
		int len = MIN(dataRemaining, MAX(0, (int)to->length-1));
		 
		if ( !pointerTo )
			length = dataRemaining;
		else
		{
			pointerFrom += sizeof( short );
			if( len > 0 )
				memcpy ( pointerTo, pointerFrom + from->dataOffset, len );

			pointerTo[ len ] = '\0';

			if ( !statusReturnData )
				from->dataOffset += len;

			if ( len && len < dataRemaining )
			{
				OdbcError *error = parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
				ret = SQL_SUCCESS_WITH_INFO;
			}
				
			length = dataRemaining;
		}
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(length);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, length, to);

	return ret;
}

int OdbcConvert::convVarStringToStringW(DescRecord * from, DescRecord * to)
{
	unsigned short * pointerFromLen = (unsigned short*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerFrom = (char*)(pointerFromLen + 1);
	WideChar * pointerTo = (WideChar*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointerTo );

	const bool fetched = from->currentFetched == parentStmt->getCurrentFetched();

	if ( !fetched )
	{ // new row read
		from->dataOffset = 0;
		from->startedReturnSQLData = false;
		from->currentFetched = parentStmt->getCurrentFetched();

		WideBuffer * buffer = WideBuffer::allocate( to, MAX( from->getBufferLength(), (int)*pointerFromLen ) );
		buffer->length = (int)from->codec.toWide( pointerFrom, *pointerFromLen, buffer->text() );
	}

	return returnWideText( from, to, WideBuffer::of( to ), pointerTo, indicatorTo, fetched, false );
}

int OdbcConvert::convVarStringSystemToString(DescRecord * from, DescRecord * to)
{
	char * pointerFrom = (char*)getAdressBindDataFrom((char*)from->dataPtr);
	char * pointerTo = (char*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULL( pointerTo );
	
	SQLRETURN ret = SQL_SUCCESS;
	unsigned short lenVar = *(unsigned short*)pointerFrom;
	int len;

	char * src = pointerFrom + 2,
		 * end = src + lenVar;

	while ( lenVar-- && *(--end) == ' ');
	len = end - src + 1;
	len = MIN(len, MAX(0,(int)to->length-1));

	if( len > 0 )
		memcpy (pointerTo, src, len);

	pointerTo[len] = 0;

	if (len && (int)len > (int)to->length)
	{
		OdbcError *error = parentStmt->postError (new OdbcError (0, "01004", "Data truncated"));
//		if (error)
//			error->setColumnNumber (column, rowNumber);
		ret = SQL_SUCCESS_WITH_INFO;
	}

	if ( to->isIndicatorSqlDa ) {
		to->headSqlVarPtr->setSqlLen(len);
	} else
	if ( indicatorTo )
		setIndicatorPtr(indicatorTo, len, to);


	return ret;
}

int OdbcConvert::convVarStringSystemToStringW(DescRecord * from, DescRecord * to)
{
	const unsigned short * lengthFrom = (unsigned short*)getAdressBindDataFrom((char*)from->dataPtr);
	const char * pointerFrom = (const char*)( lengthFrom + 1 );
	WideChar * pointerTo = (WideChar*)getAdressBindDataTo((char*)to->dataPtr);
	SQLLEN * indicatorTo = getAdressBindIndTo((char*)to->indicatorPtr);
	SQLLEN * indicatorFrom = getAdressBindIndFrom((char*)from->indicatorPtr);

	ODBCCONVERT_CHECKNULLW( pointerTo );

	int bytes = *lengthFrom;
	while ( bytes && pointerFrom[bytes - 1] == ' ' )
		--bytes;

	std::vector<WideChar> text( bytes + 1 );
	const int len = (int)from->codec.toWide( pointerFrom, bytes, text.data() );
	const int copy = MIN( len, MAX( 0, to->length / (int)sizeof( WideChar ) - 1 ) );

	if ( to->length >= (int)sizeof( WideChar ) )
	{
		memcpy( pointerTo, text.data(), copy * sizeof( WideChar ) );
		pointerTo[copy] = 0;
	}

	if ( indicatorTo )
		setIndicatorPtr( indicatorTo, len * sizeof( WideChar ), to );

	if ( copy == len )
		return SQL_SUCCESS;

	parentStmt->postError( new OdbcError( 0, "01004", "Data truncated" ) );
	return SQL_SUCCESS_WITH_INFO;
}

signed int OdbcConvert::encode_sql_date(SQLUSMALLINT day, SQLUSMALLINT month, SQLSMALLINT year)
{
/**************************************
 *
 *	n d a y
 *
 **************************************
 *
 * Functional description
 *	Convert a calendar date to a numeric day
 *	(the number of days since the base date).
 *
 **************************************/
	signed int	c, ya;

	if (month > 2)
		month -= 3;
	else
	{
		month += 9;
		year -= 1;
	}

	c = year / 100;
	ya = year - 100 * c;

	return (signed int) (((QUAD) 146097 * c) / 4 + 
		(1461 * ya) / 4 + 
		(153 * month + 2) / 5 + 
		day - 678882); //	day + 1721119 - 2400001);
}

void OdbcConvert::decode_sql_date(signed int nday, SQLUSMALLINT &mday, SQLUSMALLINT &month, SQLSMALLINT &year)
{
/**************************************
 *
 *	n d a t e
 *
 **************************************
 *
 * Functional description
 *	Convert a numeric day to [day, month, year].
 *
 * Calenders are divided into 4 year cycles.
 * 3 Non-Leap years, and 1 leap year.
 * Each cycle takes 365*4 + 1 == 1461 days.
 * There is a further cycle of 100 4 year cycles.
 * Every 100 years, the normally expected leap year
 * is not present.  Every 400 years it is.
 * This cycle takes 100 * 1461 - 3 == 146097 days
 * The origin of the constant 2400001 is unknown.
 * The origin of the constant 1721119 is unknown.
 * The difference between 2400001 and 1721119 is the
 * number of days From 0/0/0000 to our base date of
 * 11/xx/1858. (678882)
 * The origin of the constant 153 is unknown.
 *
 * This whole routine has problems with ndates
 * less than -678882 (Approx 2/1/0000).
 *
 **************************************/
	signed int	day;
	signed int	century;

//	nday -= 1721119 - 2400001;
	nday += 678882;

	century = (4 * nday - 1) / 146097;
	nday = 4 * nday - 1 - 146097 * century;
	day = nday / 4;

	nday = (4 * day + 3) / 1461;
	day = 4 * day + 3 - 1461 * nday;
	day = (day + 4) / 4;

	month = (SQLUSMALLINT)((5 * day - 3) / 153);
	day = 5 * day - 3 - 153 * month;
	mday = (SQLUSMALLINT)((day + 5) / 5);

	year = (short)(100 * century + nday);

	if (month < 10)
		month += 3;
	else
	{
		month -= 9;
		year += 1;
	}
}

signed int OdbcConvert::encode_sql_time(SQLUSMALLINT hour, SQLUSMALLINT minute, SQLUSMALLINT second)
{
	return ((hour * 60 + minute) * 60 +
				 second) * ISC_TIME_SECONDS_PRECISION;
}

void OdbcConvert::decode_sql_time(signed int ntime, SQLUSMALLINT &hour, SQLUSMALLINT &minute, SQLUSMALLINT &second)
{
	int minutes;

	minutes = ntime / (ISC_TIME_SECONDS_PRECISION * 60);
	hour = (SQLUSMALLINT)(minutes / 60);
	minute = (SQLUSMALLINT)(minutes % 60);
	second = (SQLUSMALLINT)((ntime / ISC_TIME_SECONDS_PRECISION) % 60);
}

void OdbcConvert::convertStringDateTimeToServerStringDateTime (char *& string, int &len)
{
	char * ptBeg = string;

	if ( !ptBeg || !*ptBeg )
		return;

	while( *ptBeg == ' ' ) ptBeg++;

	int offset, offsetPoint;

	if( *ptBeg != '{' )
	{
		while ( *ptBeg && !ISDIGIT( *ptBeg ) ) ptBeg++;

		if ( !ISDIGIT( *ptBeg ) )
			return;

		char * ptEnd = ptBeg + 1;

		while ( *ptEnd )
		{
			if ( *ptEnd == '.' )
			{
				int l = 5;
				while ( l-- && *++ptEnd );
				break;
			}
			ptEnd++;
		}

		len = ptEnd - ptBeg;
	}
	else
	{
		while( *++ptBeg == ' ' );
		
		if ( UPPER(*ptBeg) == 'D' )
		{
			offsetPoint = 0;
			offset = 6; // for bad variant '99-1-1'
		}
		else if ( UPPER(*ptBeg) == 'T' )
		{
			++ptBeg;
			if ( UPPER(*ptBeg) == 'S' )
			{
				offsetPoint = 19;
				offset = 12; // for bad variant '99-1-1 0:0:0'
			}
			else
			{
				offsetPoint = 8;
				offset = 5; // for bad variant '0:0:0'
			}
		}
		else
			return;

		while( *ptBeg && *ptBeg != '\'' ) ptBeg++;

		if( *ptBeg != '\'' )
			return;

		// ASSERT ( ptBeg == '\'' );
		char * ptEnd = ++ptBeg + offset;

		while( *ptEnd && *ptEnd != '\'' ) ptEnd++;

		if( *ptEnd != '\'' )
			return;

		len = ptEnd - ptBeg;

		if ( offsetPoint )
		{
			ptEnd = ptBeg + offsetPoint;
			if ( len > offsetPoint && *ptEnd == '.' )
			{
				int l = 5;
				while ( l-- && *++ptEnd !='\'' );
				len = ptEnd - ptBeg;
			}
		}
	}

	string = ptBeg;
	// validate string check Server
}

void OdbcConvert::getFirstElementFromArrayString(char * string, char *& firstChar, int &len)
{
	bool delimiter = false;
	char * ptTmp = string;

	if ( !ptTmp || !*ptTmp )
		return;

	while( *ptTmp == '{' || *ptTmp == ' ' ) 
		ptTmp++;

	if ( *ptTmp == '\'' )
	{
		delimiter = true;
		ptTmp++;
	}

	firstChar = ptTmp;

	bool cont = true;

	while( cont )
	{
		switch ( *ptTmp )
		{
		case '\0':
		case '}':
			cont = false;
			break;
		case ' ':
		case '\r':
		case '\n':
		case '\t':
			if ( !delimiter )
				cont = false;
			break;
		case ',':
			cont = false;
			break;
		case '\'':
			if ( delimiter )
			{
				if ( *(ptTmp+1) == '\'' )
					ptTmp +=2;
				else
					cont = false;
			}
			break;
		}
		ptTmp++;
	}

	len = ptTmp - firstChar - 1;
}

void OdbcConvert::setHeadSqlVar ( DescRecord * to )
{
	switch ( to->conciseType )
	{
	case SQL_C_CHAR:
		if ( to->isIndicatorSqlDa && to->dataBlobPtr )
		{
			if ( to->dataBlobPtr->isArray() )
				to->headSqlVarPtr->setTypeArray();
			else
				to->headSqlVarPtr->setTypeBlob();
		}
		else
			to->headSqlVarPtr->setTypeText();
		break;

	case SQL_C_WCHAR:
		if ( to->isIndicatorSqlDa && to->dataBlobPtr )
		{
			if ( to->dataBlobPtr->isArray() )
				to->headSqlVarPtr->setTypeArray();
			else
				to->headSqlVarPtr->setTypeBlob();
		}
		else
			to->headSqlVarPtr->setTypeText();
		break;

	case SQL_C_TINYINT:
	case SQL_C_STINYINT:
	case SQL_C_UTINYINT:
		to->headSqlVarPtr->setTypeText();
		to->headSqlVarPtr->setSqlLen( 1 );
		break;

	case SQL_C_SHORT:
	case SQL_C_SSHORT:
	case SQL_C_USHORT:
		to->headSqlVarPtr->setTypeShort();
		to->headSqlVarPtr->setSqlScale ( -to->scale );
		break;

	case SQL_C_LONG:
	case SQL_C_SLONG:
	case SQL_C_ULONG:
		to->headSqlVarPtr->setTypeLong();
		to->headSqlVarPtr->setSqlScale ( -to->scale );
		break;

	case SQL_C_FLOAT:
		to->headSqlVarPtr->setTypeFloat();
		break;

	case SQL_C_DOUBLE:
		to->headSqlVarPtr->setTypeDouble();
		to->headSqlVarPtr->setSqlScale ( -to->scale );
		break;

	case SQL_C_SBIGINT:
	case SQL_C_UBIGINT:
		to->headSqlVarPtr->setTypeInt64();
		to->headSqlVarPtr->setSqlScale ( -to->scale );
		break;

	case SQL_C_BIT:
		to->headSqlVarPtr->setTypeBoolean();
		break;

	case SQL_C_BINARY:
		break;

	case SQL_C_DATE:
	case SQL_TYPE_DATE:
		to->headSqlVarPtr->setTypeDate();
		break;

	case SQL_C_TIME:
	case SQL_TYPE_TIME:
		to->headSqlVarPtr->setTypeTime();
		break;

	case SQL_C_TIMESTAMP:
	case SQL_TYPE_TIMESTAMP:
		to->headSqlVarPtr->setTypeTimestamp();
		break;

	case SQL_C_NUMERIC:
	case SQL_DECIMAL:
		break;
	}
}

}; // end namespace OdbcJdbcLibrary
