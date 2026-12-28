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

// OdbcObject.cpp: implementation of the OdbcObject class.
//
//////////////////////////////////////////////////////////////////////

#include <stdio.h>
#include <string.h>
#include "OdbcJdbc.h"
#include "OdbcEnv.h"
#include "OdbcConnection.h"
#include "OdbcStatement.h"
#include "OdbcObject.h"
#include "OdbcError.h"
#include "IscDbc/SQLException.h"

namespace OdbcJdbcLibrary {

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

OdbcObject::OdbcObject()
{
	next = NULL; // NOMEY
	errors = NULL;
	infoPosted = false;
	sqlDiagCursorRowCount = 0;			// SQL_DIAG_CURSOR_ROW_COUNT 
	sqlDiagDynamicFunction = NULL;		// SQL_DIAG_DYNAMIC_FUNCTION 
	sqlDiagDynamicFunctionCode = 0;		// SQL_DIAG_DYNAMIC_FUNCTION_CODE
	sqlDiagNumber = 0;					// SQL_DIAG_NUMBER 
	sqlDiagReturnCode = SQL_SUCCESS;	// SQL_DIAG_RETURNCODE
	sqlDiagRowCount = 0;				// SQL_DIAG_ROW_COUNT
}

OdbcObject::~OdbcObject()
{
	clearErrors();
}

// The returned length is that of the whole text, also if only a part of it fits
SQLRETURN OdbcObject::returnStringInfo(SQLPOINTER ptr, int maxLength, SQLSMALLINT* returnLength, const char * value)
{
	SQLINTEGER length = 0;
	const SQLRETURN ret = returnStringInfo( ptr, maxLength, &length, value );

	if ( returnLength )
		*returnLength = (SQLSMALLINT)length;

	return ret;
}

SQLRETURN OdbcObject::returnStringInfo(SQLPOINTER ptr, int maxLength, SQLINTEGER *returnLength, const char *value)
{
	const int count = (int)strlen (value);

	if ( returnLength )
		*returnLength = count;

	if ( !ptr )
		return sqlSuccess();

	if ( count < maxLength )
	{
		memcpy (ptr, value, count + 1);
		return sqlSuccess();
	}

	if ( maxLength > 0 )
	{
		memcpy (ptr, value, maxLength - 1);
		((char*) ptr) [maxLength - 1] = 0;
	}

	return sqlReturn (SQL_SUCCESS_WITH_INFO, "01004", "String data, right truncated");
}

int OdbcObject::sqlReturn(int code, const char * state, const char *text, int nativeCode)
{
	postError (new OdbcError (nativeCode, state, text));

	return code;
}

int OdbcObject::sqlSuccess()
{
	if (infoPosted)
		return SQL_SUCCESS_WITH_INFO;

	return SQL_SUCCESS;
}

SQLRETURN OdbcObject::allocHandle(int handleType, SQLHANDLE * outputHandle)
{
	*outputHandle = (SQLHANDLE)NULL;

	return sqlReturn (SQL_ERROR, "HY092", "Invalid attribute/option identifier");
}

void OdbcObject::notYetImplemented(const char * msg)
{
}

int OdbcObject::stringLength(const SQLCHAR *string, int givenLength)
{
	if (!string)
		return 0;

	if (givenLength == SQL_NTS)
		return (int)strlen ((char*) string);

	return givenLength;
}

// Return "true" on overflow

bool OdbcObject::setString(const SQLCHAR * string, int stringLength, SQLCHAR * target, int targetSize, SQLSMALLINT * targetLength)
{
	if (!string)
		{
		string = (const SQLCHAR*) "";
		stringLength = 0;
		}
	else if (stringLength < 0)
		stringLength = 0;

	if (targetLength)
		*targetLength = stringLength;

	if (!target)
		return false;

	if (targetSize <= 0)
		{
		if (stringLength > 0)
			{
			postError (new OdbcError (0, "01004", "String data, right truncated"));
			return true;
			}
		return false;
		}

	const int capacity = targetSize - 1;
	if (stringLength <= capacity)
		{
		if (stringLength > 0)
			memcpy (target, string, stringLength);
		target [stringLength] = 0;
		return false;
		}

	if (capacity > 0)
		memcpy (target, string, capacity);
	target [capacity] = 0;
	postError (new OdbcError (0, "01004", "String data, right truncated"));
	return true;
}

bool OdbcObject::setString(const char * string, SQLCHAR *target, int targetSize, SQLSMALLINT * targetLength)
{
	return setString ((const SQLCHAR*) string, string ? (int)strlen (string) : 0, target, targetSize, targetLength);
}

SQLRETURN OdbcObject::sqlError(UCHAR * stateBuffer, SQLINTEGER * nativeCode, UCHAR * msgBuffer, int msgBufferLength, SWORD * msgLength)
{
	OdbcError *error = errors;

	if (error)
		{
		errors = error->next;
		SQLRETURN ret = error->sqlGetDiagRec (stateBuffer, nativeCode, msgBuffer, msgBufferLength, msgLength);
		delete error;
		return ret;
		}

	if ( stateBuffer )
		strcpy ((char*) stateBuffer, "00000");
	if ( msgBuffer && msgBufferLength > 0 )
		msgBuffer [0] = 0;
	if ( msgLength )
		*msgLength = 0;

	return SQL_NO_DATA_FOUND;
}

OdbcError* OdbcObject::postError(OdbcError * error)
{
	infoPosted = true;
	OdbcError **ptr;

	for (ptr = &errors; *ptr; ptr = &(*ptr)->next)
		;

	error->next = NULL;
	*ptr = error;
	error->connection = getConnection();

	return error;
}

void OdbcObject::operator <<(OdbcObject * obj)
{
	for (OdbcError *error = obj->errors; error; error = error->next)
		postError(error);

	infoPosted = obj->infoPosted;
	sqlDiagCursorRowCount = obj->sqlDiagCursorRowCount;
	sqlDiagDynamicFunction = obj->sqlDiagDynamicFunction;
	sqlDiagDynamicFunctionCode = obj->sqlDiagDynamicFunctionCode;
	sqlDiagNumber = obj->sqlDiagNumber;
	sqlDiagReturnCode = obj->sqlDiagReturnCode;
	sqlDiagRowCount = obj->sqlDiagRowCount;

	obj->errors = NULL;
	obj->clearErrors();
}

void OdbcObject::clearErrors()
{
	for (OdbcError *error; (error = errors);)
		{
		errors = error->next;
		delete error;
		}

	infoPosted = false;
	sqlDiagDynamicFunction = NULL;		// SQL_DIAG_DYNAMIC_FUNCTION 
	sqlDiagDynamicFunctionCode = 0;		// SQL_DIAG_DYNAMIC_FUNCTION_CODE
	sqlDiagNumber = 0;					// SQL_DIAG_NUMBER 
	sqlDiagReturnCode = SQL_SUCCESS;	// SQL_DIAG_RETURNCODE
	sqlDiagRowCount = 0;				// SQL_DIAG_ROW_COUNT
}


OdbcError* OdbcObject::postError(const char * sqlState, const SQLException &exception)
{
	return postError( new OdbcError( exception.getSqlcode(), exception.getFbcode(), sqlState, exception.getText(), exception.getSqlState() ) );
}

// Companion overload for std::exception. C++ catch ordering means a call
// site that catches SQLException first will dispatch the SQLException
// overload above and only reach this one for non-SQLException objects, so
// we can use what() directly without any runtime type check.
OdbcError* OdbcObject::postError(const char * sqlState, const std::exception &ex)
{
	return postError( new OdbcError( 0, 0, sqlState, ex.what() ) );
}

// The copy of a text without terminator stays in temp
const char * OdbcObject::getString(std::deque<std::string>& temp, const UCHAR * string, int length, const char *defaultValue)
{
	if (!string)
		return defaultValue;

	if (length == SQL_NTS)
		return (char*) string;

	temp.emplace_back( (const char*)string, length > 0 ? length : 0 );

	return temp.back().c_str();
}

OdbcError* OdbcObject::postError(const char * state, JString msg)
{
	return postError (new OdbcError (0, state, msg));
}

SQLRETURN OdbcObject::sqlGetDiagRec(int handleType, int recNumber, SQLCHAR * stateBuffer, SQLINTEGER * nativeCode, SQLCHAR * msgBuffer, int msgBufferLength, SQLSMALLINT * msgLength)
{
	int n = 1;

	for (OdbcError *error = errors; error; error = error->next, ++n)
		if (n == recNumber)
			return error->sqlGetDiagRec (stateBuffer, nativeCode, msgBuffer, msgBufferLength, msgLength);

	strcpy ((char*) stateBuffer, "00000");

	if (msgBuffer)
		msgBuffer [0] = 0;

    if ( msgLength )
        *msgLength = 0;

	return SQL_NO_DATA_FOUND;
}

SQLRETURN OdbcObject::sqlGetDiagField(int recNumber, int diagId, SQLPOINTER ptr, int bufferLength, SQLSMALLINT *stringLength)
{
	int n = 1;

	switch( diagId )
	{
	case SQL_DIAG_CURSOR_ROW_COUNT:
		*(SQLLEN*)ptr = sqlDiagCursorRowCount;	// an SQLLEN field, too
		return SQL_SUCCESS;

	case SQL_DIAG_DYNAMIC_FUNCTION:
		{
			const char *name = sqlDiagDynamicFunction ? sqlDiagDynamicFunction : "";
			const int length = (int)strlen( name );

			if ( stringLength )
				*stringLength = (SQLSMALLINT)length;

			if ( !ptr || bufferLength <= 0 )
				return SQL_SUCCESS;

			const int copied = length < bufferLength ? length : bufferLength - 1;
			memcpy( ptr, name, copied );
			((char*)ptr)[copied] = 0;
			return copied == length ? SQL_SUCCESS : SQL_SUCCESS_WITH_INFO;
		}

	case SQL_DIAG_DYNAMIC_FUNCTION_CODE:
		*(SQLINTEGER*)ptr = sqlDiagDynamicFunctionCode;
		return SQL_SUCCESS;

	case SQL_DIAG_NUMBER:
		*(SQLINTEGER*)ptr = sqlDiagNumber;
		if( ptr )
		{
			SQLSMALLINT &nCount = *stringLength;
			n = 0;
			for (OdbcError *error = errors; error; error = error->next, ++n);
			*(SDWORD*)ptr = n;
		}
		return SQL_SUCCESS;

	case SQL_DIAG_RETURNCODE:
		*(SQLRETURN*)ptr = sqlDiagReturnCode;
		return SQL_SUCCESS;

	case SQL_DIAG_ROW_COUNT:
		*(SQLLEN*)ptr = sqlDiagRowCount;	// an SQLLEN field: 8 bytes on 64-bit
		return SQL_SUCCESS;
	}

	if ( diagId == SQL_DIAG_NUMBER )
	{
		if( ptr )
		{
			SQLSMALLINT &nCount = *stringLength;
			n = 0;
			for (OdbcError *error = errors; error; error = error->next, ++n);
			*(SDWORD*)ptr = n;
		}
		return SQL_SUCCESS;
	}

	// The buffer length is only for texts
	const bool isNumber = diagId == SQL_DIAG_NATIVE || diagId == SQL_DIAG_ROW_NUMBER || diagId == SQL_DIAG_COLUMN_NUMBER;

	if ( ptr && ( bufferLength || isNumber ) )
	{
		if ( !isNumber )
			*(char*)ptr = '\0';

		for (OdbcError *error = errors; error; error = error->next, ++n)
			if (n == recNumber)
				return error->sqlGetDiagField (diagId, ptr, bufferLength, stringLength);
	}

	return SQL_NO_DATA_FOUND;
}

void OdbcObject::setCursorRowCount(int count)
{
	sqlDiagCursorRowCount = count;
}

}; // end namespace OdbcJdbcLibrary
