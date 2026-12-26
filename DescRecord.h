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
 *  The Original Code was created by James A. Starkey for IBPhoenix.
 *
 *  Copyright (c) 1999, 2000, 2001 James A. Starkey
 *  All Rights Reserved.
 */


// DescRecord.h: interface for the DescRecord class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(_DESCRECORD_H_)
#define _DESCRECORD_H_

#include "OdbcConvert.h"
#include <vector>

namespace OdbcJdbcLibrary {

using namespace IscDbcLibrary;

class DescRecord
{
public:
	DescRecord();
	~DescRecord();
	void setDefault(DescRecord *recTo);
	bool operator =(DescRecord *rec);
	void initZeroColumn();
	void allocateLocalDataPtr(int length = 0);
	void releaseAllocMemory();
	void freeLocalDataPtr();
    void beginBlobDataTransfer();
    void putBlobSegmentData (int length, const void *bytes);
    void endBlobDataTransfer();	
	// One piece of SQLPutData. A character split between two pieces goes to the second.
	void joinPiece(const WideChar *text, size_t length, std::vector<WideChar> &piece);
	// The same for its bytes, as a piece can also end within one half of UTF-16.
	// Changes value and size if something has to be added or kept for the next piece.
	void joinBytes(void *&value, SQLLEN &size, std::vector<char> &bytes);

	int getBufferLength()
	{ 
		return octetLength + 1;
	}

	// The most characters that a text parameter can have, octetLength is the most bytes
	int getMaxCharacters()
	{
		switch ( type )
		{
		case SQL_CHAR:
		case SQL_VARCHAR:
		case SQL_WCHAR:
		case SQL_WVARCHAR:
			return (int)length;
		}
		return octetLength;
	}

public:
	bool			isDefined;
	bool			isPrepared;
	bool			isBoundParam;	// IPD record as SQLBindParameter described it
	bool			isIndicatorSqlDa;
	bool			isZeroColumn;
	bool			isLocalDataPtr;  // use sqlPutData for set data_at_exec
	char			*localDataPtr;		
	SQLSMALLINT		callType; // use sqlGetData

	int				isBlobOrArray;
	bool			data_at_exec;
	bool			startedTransfer;
	int				sizeColumnExtendedFetch;
	SQLINTEGER		dataOffset;
	int				currentFetched;
	int				getDataFetched;		// the row that SQLGetData has read from, in its own records
	bool			startedReturnSQLData;
	HeadSqlVar		*headSqlVarPtr;
	Blob			*dataBlobPtr; // for blob or array 

	SQLSMALLINT		type;
	SQLSMALLINT		datetimeIntervalCode;
	SQLSMALLINT		conciseType;
	SQLINTEGER		autoUniqueValue;
	JString			baseColumnName;
	JString			baseTableName;
	SQLINTEGER		caseSensitive;
	JString			catalogName;
	SQLINTEGER		datetimeIntervalPrecision;
	SQLINTEGER		displaySize;
	SQLSMALLINT		fixedPrecScale;
	SQLINTEGER		numPrecRadix;
	JString			label;
	SQLINTEGER		length;
	JString			literalPrefix;
	JString			literalSuffix;
	JString			localTypeName;
	JString			name;
	SQLSMALLINT		nullable;
	SQLINTEGER		octetLength;
	SQLLEN			*octetLengthPtr;
	SQLSMALLINT		parameterType;
	SQLSMALLINT		precision;
	SQLSMALLINT		scale;
	JString			schemaName;
	SQLSMALLINT		searchable;
	JString			tableName;
	JString			typeName;
	SQLSMALLINT		unSigned;
	SQLSMALLINT		updaTable;
	SQLLEN			*indicatorPtr;
	SQLSMALLINT		unNamed;
	SQLPOINTER		dataPtr;
	WideCodec		codec;			// for the character set of the column or parameter
	WideChar		highSurrogate;	// the last piece of SQLPutData ended within a character
	bool			hasHalfUnit;	// ... and also within a WideChar, this is its first byte
	char			halfUnit;

public:

	ADRESS_FUNCTION fnConv;
};

}; // end namespace OdbcJdbcLibrary

#endif // !defined(_DESCRECORD_H_)
