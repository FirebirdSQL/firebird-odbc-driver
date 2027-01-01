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
 *  Copyright (c) 2004 Vladimir Tsvigun
 *  All Rights Reserved.
 */

#ifdef _WINDOWS
#include <windows.h>
#else
#include <wchar.h>
#endif
#include <stdio.h>
#include <algorithm>
#include <limits>
#include <string.h>
#include <vector>
#include "OdbcJdbc.h"
#include "OdbcEnv.h"
#include "OdbcConnection.h"
#include "OdbcStatement.h"
#include "SafeEnvThread.h"
#include "Main.h"

#define GETCONNECT_STMT( hStmt ) (((OdbcStatement*)hStmt)->connection)
#define GETCONNECT_DESC( hDesc ) (((OdbcDesc*)hDesc)->connection)
#define GETCONNECT_HNDL( hObjt ) (((OdbcObject*)hObjt)->getConnection())

extern FILE	*logFile;
using namespace OdbcJdbcLibrary;

// The ...W functions call the same code as the others, with the text converted to the
// character set of the connection before, or to UTF-16 after.

// Text from the application
class WideInput
{
	std::vector<SQLCHAR> text;
	bool isNull;
	bool lossy;

public:
	// length is a number of characters, or SQL_NTS
	WideInput( OdbcConnection *connection, const SQLWCHAR *wide, SQLINTEGER length )
		: isNull( !wide ), lossy( false )
	{
		if ( !wide )
			return;

		// With another negative length, the text may have no terminator. Nothing is read, and
		// the function refuses the length.
		const size_t units = length < 0 && length != SQL_NTS ? 0
			: wideLength( (const WideChar*)wide, length >= 0 ? (size_t)length : (size_t)-1 );
		text.resize( units * WideCodec::MAX_BYTES_PER_UNIT + 1 );
		text.resize( connection->codec.fromWide( (const WideChar*)wide, units, (char*)text.data(), text.size() - 1, &lossy ) );
		text.push_back( 0 );
	}

	operator SQLCHAR*()	{ return isNull ? NULL : text.data(); }
	int getLength() const { return isNull ? 0 : (int)text.size() - 1; }

	// The length to pass on with the converted text. A length that is not valid stays as
	// it is, for the function to refuse it.
	int lengthFor( SQLINTEGER given ) const
	{
		if ( given != SQL_NTS && given <= 0 )
			return given;
		return given == SQL_NTS && !getLength() ? SQL_NTS : getLength();
	}

	// True if the text has characters that the connection's character set does not have
	bool isLossy() const { return lossy; }
};

// Text for a function that can execute asynchronously. A call that only asks if the work is
// done has the text of the first call, and that can be gone.
static WideInput inputOf( SQLHSTMT hStmt, const SQLWCHAR *wide, SQLINTEGER length )
{
	if ( !hStmt || ((OdbcStatement*)hStmt)->isBusy() )
		return WideInput( NULL, NULL, 0 );
	return WideInput( GETCONNECT_STMT( hStmt ), wide, length );
}

// The same for a connection
static WideInput inputOfConnection( SQLHDBC hDbc, const SQLWCHAR *wide, SQLINTEGER length )
{
	if ( !hDbc || ((OdbcConnection*)hDbc)->isBusy() )
		return WideInput( NULL, NULL, 0 );
	return WideInput( (OdbcConnection*)hDbc, wide, length );
}

// Text for the application. The function writes it to this buffer, and finish(), or the
// destructor, converts it. The buffer has more room than the application's, as a character
// can need more bytes, and as the length of the whole text is wanted.
template <typename LengthType = SQLSMALLINT>
class WideOutput
{
	std::vector<SQLCHAR> text;
	SQLWCHAR	*wide;
	size_t		room;
	LengthType	*realLength;
	int			unit;
	WideCodec	codec;
	bool		finished;

public:
	// bufferLength, and the length returned to pLength, are bytes or characters
	WideOutput( OdbcConnection *connection, SQLINTEGER bufferLength, SQLPOINTER buffer, LengthType *pLength = NULL, bool isBytes = true )
		: wide( (SQLWCHAR*)buffer ), room( 0 ), realLength( pLength ), unit( isBytes ? (int)sizeof( SQLWCHAR ) : 1 ), finished( false )
	{
		if ( connection )
			codec = connection->codec;

		if ( buffer && bufferLength > 0 )
			room = bufferLength / unit;

		if ( room )
		{
			const size_t size = MAX( room * WideCodec::MAX_BYTES_PER_UNIT + 1, (size_t)4096 );
			text.assign( MIN( size, (size_t)( std::numeric_limits<SQLSMALLINT>::max )() ), 0 );
			if ( text.size() < room )
				text.resize( room );
		}
	}

	~WideOutput() { finish( SQL_SUCCESS, NULL ); }

	operator SQLCHAR*()	{ return room ? text.data() : NULL; }
	int getLength() const { return (int)text.size(); }

	// ret is what the function returned. If the text does not fit, this is reported
	// by object, if there is one.
	SQLRETURN finish( SQLRETURN ret, OdbcObject *object )
	{
		if ( finished )
			return ret;
		finished = true;

		if ( !SQL_SUCCEEDED( ret ) )
			return ret;

		if ( !room )
		{
			if ( realLength )
				*realLength = (LengthType)( *realLength * unit );
			return ret;
		}

		const char *bytes = (const char*)text.data();
		const size_t length = strnlen( bytes, text.size() );
		std::vector<WideChar> units( length + 1 );
		const size_t count = codec.toWide( bytes, length, units.data() );
		size_t copied = MIN( count, room - 1 );

		// Not half of a character
		if ( copied < count && copied && isHighSurrogate( units[copied - 1] ) )
			--copied;

		std::copy( units.begin(), units.begin() + copied, wide );
		wide[copied] = 0;

		if ( realLength )
		{
			// Longer than even this buffer: then the function knows the length
			const size_t whole = *realLength >= 0 && (size_t)*realLength >= text.size() ? (size_t)*realLength : count;
			*realLength = (LengthType)( whole * unit );
		}

		if ( copied < count && ret == SQL_SUCCESS )
		{
			ret = SQL_SUCCESS_WITH_INFO;
			if ( object )
				object->postError( "01004", "String data, right truncated" );
		}

		return ret;
	}
};

static SQLRETURN refuseText( OdbcObject *object )
{
	object->clearErrors();
	return object->sqlReturn( SQL_ERROR, "22018", "The text has characters that do not exist in the character set of the connection" );
}

// ODBC wants an even length where a buffer for text is measured in bytes. The functions for
// diagnostics round it down instead, or a program would not get to see the error it asks for.
static bool isOddLength( SQLPOINTER buffer, SQLINTEGER length )
{
	return buffer && length > 0 && length % sizeof( SQLWCHAR );
}

static SQLRETURN refuseOddLength( OdbcObject *object )
{
	object->clearErrors();
	return object->sqlReturn( SQL_ERROR, "HY090", "Invalid string or buffer length: a buffer for Unicode text needs an even number of bytes" );
}

// Shared by SQLColAttributesW and SQLColAttributeW

static SQLRETURN colAttributeW( SQLHSTMT hStmt, SQLUSMALLINT columnNumber,
							    SQLUSMALLINT fieldIdentifier, SQLPOINTER characterAttribute,
							    SQLSMALLINT bufferLength, SQLSMALLINT *stringLength,
#if defined(_WIN64) || !defined(_WIN32)
							    SQLLEN *numericAttribute )
#else
							    SQLPOINTER numericAttribute )
#endif
{
	switch ( fieldIdentifier )
	{
	case SQL_DESC_LABEL:
	case SQL_DESC_BASE_COLUMN_NAME:
	case SQL_COLUMN_NAME:
	case SQL_DESC_NAME:
	case SQL_DESC_TYPE_NAME:
	case SQL_DESC_BASE_TABLE_NAME:
	case SQL_DESC_TABLE_NAME:
	case SQL_DESC_SCHEMA_NAME:
	case SQL_DESC_CATALOG_NAME:

		if ( isOddLength( characterAttribute, bufferLength ) )
			return refuseOddLength( (OdbcStatement*) hStmt );
		if ( bufferLength >= (int)sizeof(SQLWCHAR) )
		{
			WideOutput<> CharacterAttribute( GETCONNECT_STMT( hStmt ), bufferLength, characterAttribute, stringLength );

			return reportErrors( hStmt, [&]
			{
				return CharacterAttribute.finish( ((OdbcStatement*) hStmt)->sqlColAttribute( columnNumber, fieldIdentifier,
												(SQLPOINTER)(SQLCHAR*)CharacterAttribute, CharacterAttribute.getLength(),
												stringLength, numericAttribute ), (OdbcStatement*) hStmt );
			} );
		}
		else
		{
			// Not even the terminator fits, so only the length, in bytes, is returned.
			// A negative length is passed on to be refused.
			SQLRETURN ret = ((OdbcStatement*) hStmt)->sqlColAttribute( columnNumber, fieldIdentifier,
											characterAttribute, bufferLength < 0 ? bufferLength : 0,
											stringLength, numericAttribute );
			if ( SQL_SUCCEEDED( ret ) && stringLength )
				*stringLength *= 2;
			return ret;
		}
	}

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlColAttribute( columnNumber, fieldIdentifier,
														characterAttribute, bufferLength,
														stringLength, numericAttribute );
	} );
}

///// SQLColAttributesW /////	ODBC 1.0	///// Deprecated

SQLRETURN SQL_API SQLColAttributesW( SQLHSTMT hStmt, SQLUSMALLINT columnNumber,
								    SQLUSMALLINT fieldIdentifier, SQLPOINTER characterAttribute,
								    SQLSMALLINT bufferLength, SQLSMALLINT *stringLength,
								    SQLLEN *numericAttribute )
{
	TRACE("SQLColAttributesW");
	GUARD_HSTMT( hStmt );

	return colAttributeW( hStmt, columnNumber, fieldIdentifier, characterAttribute,
						  bufferLength, stringLength, numericAttribute );
}

///// SQLConnectW /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLConnectW( SQLHDBC hDbc,
						      SQLWCHAR *serverName, SQLSMALLINT nameLength1,
						      SQLWCHAR *userName, SQLSMALLINT nameLength2,
						      SQLWCHAR *authentication, SQLSMALLINT nameLength3 )
{
	TRACE ("SQLConnectW");

	WideInput ServerName = inputOfConnection( hDbc, serverName, nameLength1 );
	WideInput UserName = inputOfConnection( hDbc, userName, nameLength2 );
	WideInput Authentication = inputOfConnection( hDbc, authentication, nameLength3 );

	SQLRETURN ret = runConnection( hDbc, SQL_API_SQLCONNECT, true, [=]() mutable
	{
		LOCK_HDBC( hDbc );
		return ((OdbcConnection*) hDbc)->sqlConnect( ServerName, ServerName.getLength(), UserName,
												UserName.getLength(), Authentication, Authentication.getLength() );
	} );
	LOG_PRINT(( logFile, 
				"SQLConnectW           : Line %d\n"
				"   +status            : %d\n"
				"   +hDbc              : %p\n"
				"   +serverName        : %S\n"
				"   +userName          : %S\n"
				"   +authentication    : %S\n\n",
					__LINE__,
					ret,
					hDbc,
					serverName ? serverName : (SQLWCHAR*)"",
					userName ? userName : (SQLWCHAR*)"",
					authentication ? authentication : (SQLWCHAR*)"" ));

	return ret;
}

///// SQLDescribeColW /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLDescribeColW( SQLHSTMT hStmt, SQLUSMALLINT columnNumber,
							      SQLWCHAR *columnName, SQLSMALLINT bufferLength,
								  SQLSMALLINT *nameLength, SQLSMALLINT *dataType, 
								  SQLULEN *columnSize, SQLSMALLINT *decimalDigits,
								  SQLSMALLINT *nullable )
{
	TRACE ("SQLDescribeColW");
	GUARD_HSTMT( hStmt );

	// Without room nothing is written: zero is reported as truncation, less is refused
	if ( bufferLength <= 0 )
		return reportErrors( hStmt, [&]
		{
			return ((OdbcStatement*) hStmt)->sqlDescribeCol( columnNumber,
														(SQLCHAR*)columnName, bufferLength,
														nameLength, dataType, columnSize,
														decimalDigits, nullable );
		} );

	WideOutput<> ColumnName( GETCONNECT_STMT( hStmt ), bufferLength, columnName, nameLength, false );

	return reportErrors( hStmt, [&]
	{
		return ColumnName.finish( ((OdbcStatement*) hStmt)->sqlDescribeCol( columnNumber,
														ColumnName, ColumnName.getLength(),
														nameLength, dataType, columnSize,
														decimalDigits, nullable ), (OdbcStatement*) hStmt );
	} );
}

///// SQLErrorW /////	ODBC 1.0	///// Deprecated

SQLRETURN SQL_API SQLErrorW( SQLHENV hEnv,
							SQLHDBC hDbc, SQLHSTMT hStmt,
							SQLWCHAR *sqlState, SQLINTEGER *nativeErrorCode,
							SQLWCHAR *msgBuffer, SQLSMALLINT msgBufferLength,
							SQLSMALLINT *msgLength )
{
	TRACE("SQLErrorW");

	OdbcConnection *connection = hStmt ? GETCONNECT_STMT( hStmt ) : (OdbcConnection*)hDbc;
	WideOutput<> State( connection, 12, sqlState );
	WideOutput<> Buffer( connection, msgBufferLength, msgBuffer, msgLength, false );

	if ( hStmt )
	{
		return readDiagnostics( SQL_HANDLE_STMT, hStmt, [&]( OdbcObject *object )
		{
			return State.finish( Buffer.finish( object->sqlError( State, nativeErrorCode, Buffer,
												 Buffer.getLength(), msgLength ), NULL ), NULL );
		} );
	}
	if ( hDbc )
	{
		return readDiagnostics( SQL_HANDLE_DBC, hDbc, [&]( OdbcObject *object )
		{
			return State.finish( Buffer.finish( object->sqlError( State, nativeErrorCode, Buffer,
												 Buffer.getLength(), msgLength ), NULL ), NULL );
		} );
	}
	if ( hEnv )
		return State.finish( Buffer.finish( ((OdbcEnv*)hEnv)->sqlError( State, nativeErrorCode, Buffer,
										  Buffer.getLength(), msgLength ), NULL ), NULL );

	State.finish( SQL_ERROR, NULL );
	Buffer.finish( SQL_ERROR, NULL );
	return SQL_INVALID_HANDLE;
}

///// SQLExecDirectW /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLExecDirectW( SQLHSTMT hStmt, SQLWCHAR *statementText, SQLINTEGER textLength )
{
	TRACE ("SQLExecDirectW");

	WideInput StatementText = inputOf( hStmt, statementText, textLength );

	return runStatement( hStmt, SQL_API_SQLEXECDIRECT, [=]() mutable
	{
		if ( StatementText.isLossy() )
			return refuseText( (OdbcStatement*) hStmt );
		return ((OdbcStatement*) hStmt)->sqlExecDirect( StatementText, StatementText.lengthFor( textLength ) );
	} );
}

///// SQLGetCursorNameW /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLGetCursorNameW( SQLHSTMT hStmt, SQLWCHAR *cursorName,
									SQLSMALLINT bufferLength,  SQLSMALLINT *nameLength )
{
	TRACE ("SQLGetCursorNameW");
	GUARD_HSTMT( hStmt );

	bool isByte = false;
	WideOutput<> CursorName( GETCONNECT_STMT( hStmt ), bufferLength, cursorName, nameLength, isByte );

	return reportErrors( hStmt, [&]
	{
		return CursorName.finish( ((OdbcStatement*) hStmt)->sqlGetCursorName( CursorName, CursorName.getLength(), nameLength ),
								  (OdbcStatement*) hStmt );
	} );
}

///// SQLPrepareW /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLPrepareW( SQLHSTMT hStmt,
							 SQLWCHAR *statementText, SQLINTEGER textLength )
{
	TRACE ("SQLPrepareW");

	WideInput StatementText = inputOf( hStmt, statementText, textLength );

	return runStatement( hStmt, SQL_API_SQLPREPARE, [=]() mutable
	{
		if ( StatementText.isLossy() )
			return refuseText( (OdbcStatement*) hStmt );
		return ((OdbcStatement*) hStmt)->sqlPrepare( StatementText, StatementText.lengthFor( textLength ) );
	} );
}

///// SQLSetCursorNameW /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLSetCursorNameW( SQLHSTMT hStmt, SQLWCHAR *cursorName,
									SQLSMALLINT nameLength )
{
	TRACE ("SQLSetCursorNameW");
	GUARD_HSTMT( hStmt );

	WideInput CursorName( GETCONNECT_STMT( hStmt ), cursorName, nameLength );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlSetCursorName( CursorName, CursorName.getLength() );
	} );
}

///// SQLColumnsW /////

SQLRETURN SQL_API SQLColumnsW( SQLHSTMT hStmt,
							  SQLWCHAR *catalogName, SQLSMALLINT nameLength1,
							  SQLWCHAR *schemaName, SQLSMALLINT nameLength2,
							  SQLWCHAR *tableName, SQLSMALLINT nameLength3,
							  SQLWCHAR *columnName, SQLSMALLINT nameLength4 )
{
	TRACE ("SQLColumnsW");

	WideInput CatalogName = inputOf( hStmt, catalogName, nameLength1 );
	WideInput SchemaName = inputOf( hStmt, schemaName, nameLength2 );
	WideInput TableName = inputOf( hStmt, tableName, nameLength3 );
	WideInput ColumnName = inputOf( hStmt, columnName, nameLength4 );

	return runStatement( hStmt, SQL_API_SQLCOLUMNS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlColumns( CatalogName, CatalogName.getLength(),
													SchemaName, SchemaName.getLength(),
													TableName, TableName.getLength(),
													ColumnName, ColumnName.getLength() );
	} );
}

///// SQLDriverConnectW /////

SQLRETURN SQL_API SQLDriverConnectW( SQLHDBC hDbc, SQLHWND hWnd, SQLWCHAR *szConnStrIn,
								 	SQLSMALLINT cbConnStrIn, SQLWCHAR *szConnStrOut,
									SQLSMALLINT cbConnStrOutMax, SQLSMALLINT *pcbConnStrOut,
									SQLUSMALLINT fDriverCompletion )
{
	TRACE ("SQLDriverConnectW");

	WideInput ConnStrIn = inputOfConnection( hDbc, szConnStrIn, cbConnStrIn );

	// A dialog belongs into the thread of the program
	SQLRETURN ret = runConnection( hDbc, SQL_API_SQLDRIVERCONNECT, fDriverCompletion == SQL_DRIVER_NOPROMPT, [=]() mutable
	{
		LOCK_HDBC( hDbc );
		// The connection string goes back the way it came: its character set is only
		// that of the connection once there is one
		WideOutput<> ConnStrOut( (OdbcConnection*)hDbc, cbConnStrOutMax, szConnStrOut, pcbConnStrOut, false );
		return ConnStrOut.finish( ((OdbcConnection*) hDbc)->sqlDriverConnect( hWnd, ConnStrIn, ConnStrIn.getLength(),
													ConnStrOut, ConnStrOut.getLength(), pcbConnStrOut,
													fDriverCompletion ), (OdbcConnection*) hDbc );
	} );
	LOG_PRINT(( logFile, 
				"SQLDriverConnectW     : Line %d\n"
				"   +status            : %d\n"
				"   +hDbc              : %p\n"
				"   +szConnStrIn       : %s\n"
				"   +szConnStrOut      : %S\n\n",
					__LINE__,
					ret,
					hDbc,
					szConnStrIn ? (char*)(SQLCHAR*)ConnStrIn : "",
					szConnStrOut ? (wchar_t*)szConnStrOut : L"" ));

	return ret;
}

///// SQLGetConnectOptionW /////  Level 1	///// Deprecated

SQLRETURN SQL_API SQLGetConnectOptionW( SQLHDBC hDbc, SQLUSMALLINT option, SQLPOINTER value )
{
	TRACE ("SQLGetConnectOptionW");
	GUARD_HDBC( hDbc );

	int bufferLength;

	switch ( option )
	{
	case SQL_ATTR_CURRENT_CATALOG:
	case SQL_ATTR_TRACEFILE:
	case SQL_ATTR_TRANSLATE_LIB:
		{
			bufferLength = SQL_MAX_OPTION_STRING_LENGTH;

			WideOutput<> ConnStrOut( (OdbcConnection*)hDbc, bufferLength, value );

			return reportErrors( hDbc, [&]
			{
				return ConnStrOut.finish( ((OdbcConnection*) hDbc)->sqlGetConnectAttr( option,
														ConnStrOut, ConnStrOut.getLength(), NULL ), (OdbcConnection*) hDbc );
			} );
		}
	default:
		bufferLength = 0;
	}

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlGetConnectAttr( option, value, bufferLength, NULL);
	} );
}

///// SQLGetInfoW /////

SQLRETURN SQL_API SQLGetInfoW( SQLHDBC hDbc, SQLUSMALLINT infoType, SQLPOINTER infoValue,
							  SQLSMALLINT bufferLength, SQLSMALLINT *stringLength )
{
	TRACE ("SQLGetInfoW");
	GUARD_HDBC( hDbc );

	switch ( infoType )
	{
	case SQL_ACCESSIBLE_PROCEDURES:
	case SQL_ACCESSIBLE_TABLES:
	case SQL_CATALOG_NAME:
	case SQL_CATALOG_NAME_SEPARATOR:
	case SQL_CATALOG_TERM:
	case SQL_COLLATION_SEQ:
	case SQL_COLUMN_ALIAS:
	case SQL_DATA_SOURCE_NAME:
	case SQL_DATA_SOURCE_READ_ONLY:
	case SQL_DATABASE_NAME:
	case SQL_DBMS_NAME:
	case SQL_DBMS_VER:
	case SQL_DESCRIBE_PARAMETER:
	case SQL_DM_VER:
	case SQL_DRIVER_NAME:
	case SQL_DRIVER_ODBC_VER:
	case SQL_DRIVER_VER:
	case SQL_EXPRESSIONS_IN_ORDERBY:
	case SQL_IDENTIFIER_QUOTE_CHAR:
	case SQL_INTEGRITY:
	case SQL_KEYWORDS:
	case SQL_LIKE_ESCAPE_CLAUSE:
	case SQL_MAX_ROW_SIZE_INCLUDES_LONG:
	case SQL_MULT_RESULT_SETS:
	case SQL_MULTIPLE_ACTIVE_TXN:
	case SQL_NEED_LONG_DATA_LEN:
	case SQL_ODBC_VER:
	case SQL_ORDER_BY_COLUMNS_IN_SELECT:
	case SQL_OUTER_JOINS:
	case SQL_PROCEDURE_TERM:
	case SQL_PROCEDURES:
	case SQL_ROW_UPDATES:
	case SQL_SCHEMA_TERM:
	case SQL_SEARCH_PATTERN_ESCAPE:
	case SQL_SERVER_NAME:
	case SQL_SPECIAL_CHARACTERS:
	case SQL_TABLE_TERM:
	case SQL_USER_NAME:
	case SQL_XOPEN_CLI_YEAR:

		if ( isOddLength( infoValue, bufferLength ) )
			return refuseOddLength( (OdbcConnection*) hDbc );
		if ( bufferLength > 0 )
		{
			WideOutput<> InfoValue( (OdbcConnection*)hDbc, bufferLength, infoValue, stringLength );

			return reportErrors( hDbc, [&]
			{
				return InfoValue.finish( ((OdbcConnection*) hDbc)->sqlGetInfo( infoType, (SQLPOINTER)(SQLCHAR*)InfoValue,
															InfoValue.getLength(), stringLength ), (OdbcConnection*) hDbc );
			} );
		}
		else
		{
			SQLRETURN ret = ((OdbcConnection*) hDbc)->sqlGetInfo( infoType, infoValue,
															bufferLength, stringLength );
			if ( stringLength )
				*stringLength *= 2;
			return ret;
		}
	}

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlGetInfo( infoType, infoValue,
														bufferLength, stringLength );
	} );
}

///// SQLGetTypeInfoW /////

SQLRETURN SQL_API SQLGetTypeInfoW( SQLHSTMT hStmt, SQLSMALLINT dataType )
{
	TRACE ("SQLGetTypeInfoW");

	return runStatement( hStmt, SQL_API_SQLGETTYPEINFO, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlGetTypeInfo( dataType );
	} );
}

///// SQLSetConnectOptionW /////  Level 1	///// Deprecated

SQLRETURN SQL_API SQLSetConnectOptionW( SQLHDBC hDbc, SQLUSMALLINT option, SQLULEN value )
{
	TRACE ("SQLSetConnectOptionW");
	GUARD_HDBC( hDbc );

	switch ( option )
	{
	case SQL_ATTR_CURRENT_CATALOG:
	case SQL_ATTR_TRACEFILE:
	case SQL_ATTR_TRANSLATE_LIB:
		{
			// There is no length, so the value is terminated
			WideInput Value( (OdbcConnection*)hDbc, (SQLWCHAR *)value, SQL_NTS );

			return reportErrors( hDbc, [&]
			{
				return ((OdbcConnection*) hDbc)->sqlSetConnectAttr( option, 
													(SQLPOINTER)(SQLCHAR*)Value, Value.getLength() );
			} );
		}
	}

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlSetConnectAttr( option, (SQLPOINTER)value, 0 );
	} );
}


///// SQLSpecialColumnsW /////

SQLRETURN SQL_API SQLSpecialColumnsW( SQLHSTMT hStmt, SQLUSMALLINT identifierType,
									 SQLWCHAR *catalogName, SQLSMALLINT nameLength1,
									 SQLWCHAR *schemaName, SQLSMALLINT nameLength2,
									 SQLWCHAR *tableName, SQLSMALLINT nameLength3,
									 SQLUSMALLINT scope, SQLUSMALLINT nullable )
{
	TRACE ("SQLSpecialColumnsW");

	WideInput CatalogName = inputOf( hStmt, catalogName, nameLength1 );
	WideInput SchemaName = inputOf( hStmt, schemaName, nameLength2 );
	WideInput TableName = inputOf( hStmt, tableName, nameLength3 );

	return runStatement( hStmt, SQL_API_SQLSPECIALCOLUMNS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlSpecialColumns( identifierType,
															CatalogName, CatalogName.getLength(),
															SchemaName, SchemaName.getLength(),
															TableName, TableName.getLength(),
															scope, nullable);
	} );
}

///// SQLStatisticsW /////

SQLRETURN SQL_API SQLStatisticsW( SQLHSTMT hStmt,
								 SQLWCHAR *catalogName, SQLSMALLINT nameLength1,
								 SQLWCHAR *schemaName, SQLSMALLINT nameLength2,
								 SQLWCHAR *tableName, SQLSMALLINT nameLength3,
								 SQLUSMALLINT unique, SQLUSMALLINT reserved )
{
	TRACE ("SQLStatisticsW");

	WideInput CatalogName = inputOf( hStmt, catalogName, nameLength1 );
	WideInput SchemaName = inputOf( hStmt, schemaName, nameLength2 );
	WideInput TableName = inputOf( hStmt, tableName, nameLength3 );

	return runStatement( hStmt, SQL_API_SQLSTATISTICS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlStatistics( CatalogName, CatalogName.getLength(),
														SchemaName, SchemaName.getLength(),
														TableName, TableName.getLength(),
														unique, reserved );
	} );
}

///// SQLTablesW /////

SQLRETURN SQL_API SQLTablesW( SQLHSTMT hStmt,
							 SQLWCHAR *catalogName, SQLSMALLINT nameLength1,
							 SQLWCHAR *schemaName, SQLSMALLINT nameLength2,
							 SQLWCHAR *tableName, SQLSMALLINT nameLength3,
							 SQLWCHAR *tableType, SQLSMALLINT nameLength4 )
{
	TRACE ("SQLTablesW");

	WideInput CatalogName = inputOf( hStmt, catalogName, nameLength1 );
	WideInput SchemaName = inputOf( hStmt, schemaName, nameLength2 );
	WideInput TableName = inputOf( hStmt, tableName, nameLength3 );
	WideInput TableType = inputOf( hStmt, tableType, nameLength4 );

	return runStatement( hStmt, SQL_API_SQLTABLES, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlTables( CatalogName, CatalogName.getLength(),
													SchemaName, SchemaName.getLength(),
													TableName, TableName.getLength(),
													TableType, TableType.getLength() );
	} );
}

///// SQLBrowseConnectW /////

SQLRETURN SQL_API SQLBrowseConnectW( SQLHDBC hDbc,
									SQLWCHAR *szConnStrIn, SQLSMALLINT cbConnStrIn,
									SQLWCHAR *szConnStrOut, SQLSMALLINT cbConnStrOutMax,
									SQLSMALLINT *pcbConnStrOut )
{
	TRACE ("SQLBrowseConnectW");

	WideInput ConnStrIn = inputOfConnection( hDbc, szConnStrIn, cbConnStrIn );

	return runConnection( hDbc, SQL_API_SQLBROWSECONNECT, true, [=]() mutable
	{
		LOCK_HDBC( hDbc );
		WideOutput<> ConnStrOut( (OdbcConnection*)hDbc, cbConnStrOutMax, szConnStrOut, pcbConnStrOut, false );

		SQLRETURN ret = ((OdbcConnection*) hDbc)->sqlBrowseConnect( ConnStrIn, ConnStrIn.getLength(),
													  ConnStrOut, ConnStrOut.getLength(),
													  pcbConnStrOut );
		if ( ret == SQL_NEED_DATA )		// the string says what is missing
		{
			ConnStrOut.finish( SQL_SUCCESS, NULL );
			return ret;
		}
		return ConnStrOut.finish( ret, (OdbcConnection*) hDbc );
	} );
}

///// SQLDataSourcesW /////

SQLRETURN SQL_API SQLDataSourcesW( SQLHENV hEnv,
								  SQLUSMALLINT direction, SQLWCHAR *serverName,
								  SQLSMALLINT bufferLength1, SQLSMALLINT *nameLength1,
								  SQLWCHAR *description, SQLSMALLINT bufferLength2,
								  SQLSMALLINT *nameLength2 )
{
	TRACE ("SQLDataSourcesW");
	GUARD_ENV( hEnv );

	WideOutput<> ServerName( NULL, bufferLength1, serverName, nameLength1, false );
	WideOutput<> Description( NULL, bufferLength2, description, nameLength2, false );

	SQLRETURN ret = reportErrors( hEnv, [&]
	{
		return ((OdbcEnv*)hEnv)->sqlDataSources( direction, ServerName,
												ServerName.getLength(), nameLength1, Description,
												Description.getLength(), nameLength2 );
	} );
	return Description.finish( ServerName.finish( ret, (OdbcEnv*)hEnv ), (OdbcEnv*)hEnv );
}

///// SQLForeignKeysW /////

SQLRETURN SQL_API SQLForeignKeysW( SQLHSTMT hStmt,
								  SQLWCHAR *szPkCatalogName, SQLSMALLINT cbPkCatalogName,
								  SQLWCHAR *szPkSchemaName, SQLSMALLINT cbPkSchemaName,
								  SQLWCHAR *szPkTableName, SQLSMALLINT cbPkTableName,
								  SQLWCHAR *szFkCatalogName, SQLSMALLINT cbFkCatalogName,
								  SQLWCHAR *szFkSchemaName, SQLSMALLINT cbFkSchemaName,
								  SQLWCHAR *szFkTableName, SQLSMALLINT cbFkTableName )
{
	TRACE ("SQLForeignKeysW");

	WideInput PkCatalogName = inputOf( hStmt, szPkCatalogName, cbPkCatalogName );
	WideInput PkSchemaName = inputOf( hStmt, szPkSchemaName, cbPkSchemaName );
	WideInput PkTableName = inputOf( hStmt, szPkTableName, cbPkTableName );
	WideInput FkCatalogName = inputOf( hStmt, szFkCatalogName, cbFkCatalogName );
	WideInput FkSchemaName = inputOf( hStmt, szFkSchemaName, cbFkSchemaName );
	WideInput FkTableName = inputOf( hStmt, szFkTableName, cbFkTableName );

	return runStatement( hStmt, SQL_API_SQLFOREIGNKEYS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlForeignKeys( PkCatalogName, PkCatalogName.getLength(),
														PkSchemaName, PkSchemaName.getLength(),
														PkTableName, PkTableName.getLength(),
														FkCatalogName, FkCatalogName.getLength(),
														FkSchemaName, FkSchemaName.getLength(),
														FkTableName, FkTableName.getLength() );
	} );
}

///// SQLNativeSqlW /////

SQLRETURN SQL_API SQLNativeSqlW( SQLHDBC hDbc,
								SQLWCHAR *szSqlStrIn, SQLINTEGER cbSqlStrIn,
								SQLWCHAR *szSqlStr, SQLINTEGER cbSqlStrMax,
								SQLINTEGER *pcbSqlStr )
{
	TRACE ("SQLNativeSqlW");
	GUARD_HDBC( hDbc );

	OdbcConnection *connection = (OdbcConnection*)hDbc;

	if ( cbSqlStrIn < 0 && cbSqlStrIn != SQL_NTS )
	{
		connection->clearErrors();
		return connection->sqlReturn( SQL_ERROR, "HY090", "Invalid string or buffer length" );
	}

	// All lengths are numbers of characters. The text is translated in full
	// first, as its length in the character set of the connection may differ.
	WideInput SqlStrIn( connection, szSqlStrIn, cbSqlStrIn );
	if ( SqlStrIn.isLossy() )
		return refuseText( connection );
	const char *sqlIn = (const char*)(SQLCHAR*)SqlStrIn;
	std::vector<char> native( sqlIn ? nativeSqlBufferSize( sqlIn, SqlStrIn.getLength() ) : 1 );
	SQLINTEGER nativeLength = 0;

	SQLRETURN ret = reportErrors( hDbc, [&]
	{
		return connection->sqlNativeSql( SqlStrIn, SqlStrIn.getLength(),
										 (SQLCHAR*)native.data(), (SQLINTEGER)native.size(), &nativeLength );
	} );
	if ( !SQL_SUCCEEDED( ret ) )
		return ret;

	if ( szSqlStr && cbSqlStrMax < 0 )
		return connection->sqlReturn( SQL_ERROR, "HY090", "Invalid string or buffer length" );

	std::vector<WideChar> wide( nativeLength + 1 );
	const SQLINTEGER length = (SQLINTEGER)connection->codec.toWide( native.data(), nativeLength, wide.data() );

	if ( pcbSqlStr )
		*pcbSqlStr = length;

	if ( !szSqlStr )
		return ret;

	if ( cbSqlStrMax > 0 )
	{
		const SQLINTEGER copied = std::min<SQLINTEGER>( length, cbSqlStrMax - 1 );
		std::copy( wide.begin(), wide.begin() + copied, szSqlStr );
		szSqlStr[copied] = 0;
	}

	if ( length >= cbSqlStrMax )
		return connection->sqlReturn( SQL_SUCCESS_WITH_INFO, "01004", "String data, right truncated" );

	return ret;
}

///// SQLPrimaryKeysW /////

SQLRETURN SQL_API SQLPrimaryKeysW( SQLHSTMT hStmt, 
								  SQLWCHAR *szCatalogName, SQLSMALLINT cbCatalogName,
								  SQLWCHAR *szSchemaName, SQLSMALLINT cbSchemaName,
								  SQLWCHAR *szTableName, SQLSMALLINT cbTableName )
{
	TRACE ("SQLPrimaryKeysW");

	WideInput CatalogName = inputOf( hStmt, szCatalogName, cbCatalogName );
	WideInput SchemaName = inputOf( hStmt, szSchemaName, cbSchemaName );
	WideInput TableName = inputOf( hStmt, szTableName, cbTableName );

	return runStatement( hStmt, SQL_API_SQLPRIMARYKEYS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlPrimaryKeys( CatalogName, CatalogName.getLength(),
														SchemaName, SchemaName.getLength(),
														TableName, TableName.getLength() );
	} );
}

///// SQLProcedureColumnsW /////

SQLRETURN SQL_API SQLProcedureColumnsW( SQLHSTMT hStmt,
									   SQLWCHAR *szCatalogName, SQLSMALLINT cbCatalogName,
									   SQLWCHAR *szSchemaName, SQLSMALLINT cbSchemaName,
									   SQLWCHAR *szProcName, SQLSMALLINT cbProcName,
									   SQLWCHAR *szColumnName, SQLSMALLINT cbColumnName )
{
	TRACE ("SQLProcedureColumnsW");

	WideInput CatalogName = inputOf( hStmt, szCatalogName, cbCatalogName );
	WideInput SchemaName = inputOf( hStmt, szSchemaName, cbSchemaName );
	WideInput ProcName = inputOf( hStmt, szProcName, cbProcName );
	WideInput ColumnName = inputOf( hStmt, szColumnName, cbColumnName );

	return runStatement( hStmt, SQL_API_SQLPROCEDURECOLUMNS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlProcedureColumns( CatalogName, CatalogName.getLength(),
															 SchemaName, SchemaName.getLength(),
															 ProcName, ProcName.getLength(),
															 ColumnName, ColumnName.getLength() );
	} );
}

///// SQLProceduresW /////

SQLRETURN SQL_API SQLProceduresW( SQLHSTMT hStmt,
								 SQLWCHAR *szCatalogName, SQLSMALLINT cbCatalogName,
								 SQLWCHAR *szSchemaName, SQLSMALLINT cbSchemaName,
								 SQLWCHAR *szProcName, SQLSMALLINT cbProcName )
{
	TRACE ("SQLProceduresW");

	WideInput CatalogName = inputOf( hStmt, szCatalogName, cbCatalogName );
	WideInput SchemaName = inputOf( hStmt, szSchemaName, cbSchemaName );
	WideInput ProcName = inputOf( hStmt, szProcName, cbProcName );

	return runStatement( hStmt, SQL_API_SQLPROCEDURES, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlProcedures( CatalogName, CatalogName.getLength(),
													   SchemaName, SchemaName.getLength(),
													   ProcName, ProcName.getLength() );
	} );
}

///// SQLTablePrivilegesW /////

SQLRETURN SQL_API SQLTablePrivilegesW( SQLHSTMT hStmt,
									  SQLWCHAR *szCatalogName, SQLSMALLINT cbCatalogName,
									  SQLWCHAR *szSchemaName, SQLSMALLINT cbSchemaName,
									  SQLWCHAR *szTableName, SQLSMALLINT cbTableName )
{
	TRACE ("SQLTablePrivilegesW");

	WideInput CatalogName = inputOf( hStmt, szCatalogName, cbCatalogName );
	WideInput SchemaName = inputOf( hStmt, szSchemaName, cbSchemaName );
	WideInput TableName = inputOf( hStmt, szTableName, cbTableName );

	return runStatement( hStmt, SQL_API_SQLTABLEPRIVILEGES, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlTablePrivileges( CatalogName, CatalogName.getLength(),
															SchemaName, SchemaName.getLength(),
															TableName, TableName.getLength() );
	} );
}

///// SQLColumnPrivilegesW /////

SQLRETURN SQL_API SQLColumnPrivilegesW( SQLHSTMT hStmt,
									   SQLWCHAR *szCatalogName, SQLSMALLINT cbCatalogName,
									   SQLWCHAR *szSchemaName, SQLSMALLINT cbSchemaName,
									   SQLWCHAR *szTableName, SQLSMALLINT cbTableName,
									   SQLWCHAR *szColumnName, SQLSMALLINT cbColumnName )
{
	TRACE ("SQLColumnPrivilegesW");

	WideInput CatalogName = inputOf( hStmt, szCatalogName, cbCatalogName );
	WideInput SchemaName = inputOf( hStmt, szSchemaName, cbSchemaName );
	WideInput TableName = inputOf( hStmt, szTableName, cbTableName );
	WideInput ColumnName = inputOf( hStmt, szColumnName, cbColumnName );

	return runStatement( hStmt, SQL_API_SQLCOLUMNPRIVILEGES, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlColumnPrivileges( CatalogName, CatalogName.getLength(),
															 SchemaName, SchemaName.getLength(),
															 TableName, TableName.getLength(),
															 ColumnName, ColumnName.getLength() );
	} );
}

///// SQLDriversW /////

SQLRETURN SQL_API SQLDriversW( SQLHENV hEnv, SQLUSMALLINT fDirection,
							  SQLWCHAR *szDriverDesc, SQLSMALLINT cbDriverDescMax,
							  SQLSMALLINT *pcbDriverDesc,
							  SQLWCHAR *szDriverAttributes, SQLSMALLINT cbDrvrAttrMax,
							  SQLSMALLINT *pcbDrvrAttr )
{
	TRACE ("SQLDriversW");
	GUARD_ENV( hEnv );

	WideOutput<> DriverDesc( NULL, cbDriverDescMax, szDriverDesc, pcbDriverDesc, false );
	WideOutput<> DriverAttributes( NULL, cbDrvrAttrMax, szDriverAttributes, pcbDrvrAttr, false );

	SQLRETURN ret = reportErrors( hEnv, [&]
	{
		return ((OdbcEnv*) hEnv)->sqlDrivers( fDirection, DriverDesc, DriverDesc.getLength(),
											pcbDriverDesc, DriverAttributes, DriverAttributes.getLength(),
											pcbDrvrAttr );
	} );
	return DriverAttributes.finish( DriverDesc.finish( ret, (OdbcEnv*) hEnv ), (OdbcEnv*) hEnv );
}

///// SQLColAttributeW ///// ODBC 3.0 ///// ISO 92

SQLRETURN SQL_API SQLColAttributeW( SQLHSTMT hStmt, SQLUSMALLINT columnNumber,
								   SQLUSMALLINT fieldIdentifier, SQLPOINTER characterAttribute,
								   SQLSMALLINT bufferLength, SQLSMALLINT *stringLength,
#if defined(_WIN64) || !defined(_WIN32)
								   SQLLEN *numericAttribute )
#else
								   SQLPOINTER numericAttribute )
#endif
{
	TRACE ("SQLColAttributeW");
	GUARD_HSTMT( hStmt );

	return colAttributeW( hStmt, columnNumber, fieldIdentifier, characterAttribute,
						  bufferLength, stringLength, numericAttribute );
}

///// SQLGetConnectAttrW /////

SQLRETURN SQL_API SQLGetConnectAttrW( SQLHDBC hDbc,
								     SQLINTEGER attribute, SQLPOINTER value,
								     SQLINTEGER bufferLength, SQLINTEGER *stringLength )
{
	TRACE ("SQLGetConnectAttrW");
	GUARD_HDBC( hDbc );

	switch ( attribute )
	{
	case SQL_ATTR_CURRENT_CATALOG:
	case SQL_ATTR_TRACEFILE:
	case SQL_ATTR_TRANSLATE_LIB:
		if ( bufferLength > 0 || bufferLength == SQL_NTS )
		{
			if ( isOddLength( value, bufferLength ) )
				return refuseOddLength( (OdbcConnection*) hDbc );

			WideOutput<SQLINTEGER> Value( (OdbcConnection*)hDbc, bufferLength, value, stringLength );

			return reportErrors( hDbc, [&]
			{
				return Value.finish( ((OdbcConnection*) hDbc)->sqlGetConnectAttr( attribute,
												(SQLPOINTER)(SQLCHAR*)Value, Value.getLength(), stringLength ), (OdbcConnection*) hDbc );
			} );
		}
	}

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlGetConnectAttr( attribute, value,
															bufferLength, stringLength );
	} );
}

///// SQLGetDescFieldW /////

SQLRETURN SQL_API SQLGetDescFieldW( SQLHDESC hDesc, SQLSMALLINT recNumber,
								   SQLSMALLINT fieldIdentifier, SQLPOINTER value, 
								   SQLINTEGER bufferLength, SQLINTEGER *stringLength )
{
	TRACE ("SQLGetDescFieldW");
	GUARD_HDESC( hDesc );

	switch ( fieldIdentifier )
	{
	case SQL_DESC_BASE_COLUMN_NAME:
	case SQL_DESC_BASE_TABLE_NAME:
	case SQL_DESC_CATALOG_NAME:
	case SQL_DESC_LABEL:
	case SQL_DESC_LITERAL_PREFIX:
	case SQL_DESC_LITERAL_SUFFIX:
	case SQL_DESC_LOCAL_TYPE_NAME:
	case SQL_DESC_NAME:
	case SQL_DESC_SCHEMA_NAME:
	case SQL_DESC_TABLE_NAME:
	case SQL_DESC_TYPE_NAME:

		if ( bufferLength > 0 || bufferLength == SQL_NTS )
		{
			if ( isOddLength( value, bufferLength ) )
				return refuseOddLength( (OdbcDesc*) hDesc );

			WideOutput<SQLINTEGER> Value( GETCONNECT_DESC( hDesc ), bufferLength, value, stringLength );

			return reportErrors( hDesc, [&]
			{
				return Value.finish( ((OdbcDesc*) hDesc)->sqlGetDescField( recNumber, fieldIdentifier,
												(SQLPOINTER)(SQLCHAR*)Value, Value.getLength(), stringLength ), (OdbcDesc*) hDesc );
			} );
		}
	}

	return reportErrors( hDesc, [&]
	{
		return ((OdbcDesc*) hDesc)->sqlGetDescField( recNumber, fieldIdentifier,
													value, bufferLength, stringLength );
	} );
}

///// SQLGetDescRecW /////

SQLRETURN SQL_API SQLGetDescRecW( SQLHDESC hDesc,
								 SQLSMALLINT recNumber, SQLWCHAR *name,
								 SQLSMALLINT bufferLength, SQLSMALLINT *stringLength,
								 SQLSMALLINT *type, SQLSMALLINT *subType, 
								 SQLLEN     *length, SQLSMALLINT *precision, 
								 SQLSMALLINT *scale, SQLSMALLINT *nullable )
{
	TRACE ("SQLGetDescRecW");
	GUARD_HDESC( hDesc );

	WideOutput<> Name( GETCONNECT_DESC( hDesc ), bufferLength, name, stringLength, false );

	return reportErrors( hDesc, [&]
	{
		return Name.finish( ((OdbcDesc*) hDesc)->sqlGetDescRec( recNumber, Name, Name.getLength(),
												  stringLength, type, subType,
												  length, precision, scale, nullable ), (OdbcDesc*) hDesc );
	} );
}

///// SQLGetDiagFieldW /////

SQLRETURN SQL_API SQLGetDiagFieldW( SQLSMALLINT handleType, SQLHANDLE handle,
								   SQLSMALLINT recNumber, SQLSMALLINT diagIdentifier,
								   SQLPOINTER diagInfo, SQLSMALLINT bufferLength,
								   SQLSMALLINT *stringLength )
{
	TRACE ("SQLGetDiagFieldW");
	CHECK_HANDLE( handle );

	switch ( diagIdentifier )
	{
	case SQL_DIAG_DYNAMIC_FUNCTION:
	case SQL_DIAG_CLASS_ORIGIN:
	case SQL_DIAG_CONNECTION_NAME:
	case SQL_DIAG_MESSAGE_TEXT:
	case SQL_DIAG_SERVER_NAME:
	case SQL_DIAG_SQLSTATE:
	case SQL_DIAG_SUBCLASS_ORIGIN:

		if ( bufferLength > 0 || bufferLength == SQL_NTS )
		{
			WideOutput<> DiagInfo( GETCONNECT_HNDL( handle ), bufferLength, diagInfo, stringLength );

			// The diagnostic functions report nothing about themselves
			return readDiagnostics( handleType, handle, [&]( OdbcObject *object )
			{
				return DiagInfo.finish( object->sqlGetDiagField( recNumber, diagIdentifier,
											(SQLPOINTER)(SQLCHAR*)DiagInfo, DiagInfo.getLength(), stringLength ), NULL );
			} );
		}
	}

	return readDiagnostics( handleType, handle, [&]( OdbcObject *object )
	{
		return object->sqlGetDiagField( recNumber, diagIdentifier, diagInfo, bufferLength, stringLength );
	} );
}

///// SQLGetDiagRecW /////

SQLRETURN SQL_API SQLGetDiagRecW( SQLSMALLINT handleType, SQLHANDLE handle,
								 SQLSMALLINT recNumber, SQLWCHAR *sqlState,
								 SQLINTEGER *nativeError, SQLWCHAR *messageText,
								 SQLSMALLINT bufferLength, SQLSMALLINT *textLength )
{
	TRACE ("SQLGetDiagRecW");
	CHECK_HANDLE( handle );

	WideOutput<> State( GETCONNECT_HNDL( handle ), 12, sqlState );
// MSDN
// DOC: ODBC Spec Incorrectly says SQLGetDiagRecW Takes in Bufferlength as the Number of Bytes
// PSS ID Number: 243526
// Article Last Modified on 8/23/2001

// should be Number of Bytes!!!
// however ODBC.DLL wait Number of Character
	bool isByte = false;
	WideOutput<> MessageText( GETCONNECT_HNDL( handle ), bufferLength, messageText, textLength, isByte );

	return readDiagnostics( handleType, handle, [&]( OdbcObject *object )
	{
		return State.finish( MessageText.finish( object->sqlGetDiagRec( handleType, recNumber, State,
												 nativeError, MessageText,
												 MessageText.getLength(), textLength ), NULL ), NULL );
	} );
}

///// SQLGetStmtAttrW /////

SQLRETURN SQL_API SQLGetStmtAttrW( SQLHSTMT hStmt,
								  SQLINTEGER attribute, SQLPOINTER value,
								  SQLINTEGER bufferLength, SQLINTEGER *stringLength )
{
	TRACE ("SQLGetStmtAttrW");
	GUARD_HSTMT( hStmt );

	switch ( attribute )
	{
	case SQL_FBGETSTMT_PLAN:
	case SQL_FBGETSTMT_TYPE:
	case SQL_FBGETSTMT_INFO:

		if ( bufferLength <= SQL_LEN_BINARY_ATTR_OFFSET )
			bufferLength = -bufferLength + SQL_LEN_BINARY_ATTR_OFFSET;
		else if ( bufferLength > 0 || bufferLength == SQL_NTS )
		{
			if ( isOddLength( value, bufferLength ) )
				return refuseOddLength( (OdbcStatement*) hStmt );

			WideOutput<SQLINTEGER> Value( GETCONNECT_STMT( hStmt ), bufferLength, value, stringLength );

			return reportErrors( hStmt, [&]
			{
				return Value.finish( ((OdbcStatement*) hStmt)->sqlGetStmtAttr( attribute,
												(SQLPOINTER)(SQLCHAR*)Value, Value.getLength(), stringLength ), (OdbcStatement*) hStmt );
			} );
		}
	}

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlGetStmtAttr( attribute, value,
														bufferLength, stringLength );
	} );
}

///// SQLSetConnectAttrW /////

SQLRETURN SQL_API SQLSetConnectAttrW( SQLHDBC hDbc, SQLINTEGER attribute,
									 SQLPOINTER value, SQLINTEGER stringLength )
{
	TRACE ("SQLSetConnectAttrW");
	GUARD_HDBC( hDbc );

	switch ( attribute )
	{
	case SQL_ATTR_CURRENT_CATALOG:
	case SQL_ATTR_TRACEFILE:
	case SQL_ATTR_TRANSLATE_LIB:

		if ( stringLength > 0 || stringLength == SQL_NTS )
		{
			WideInput Value( (OdbcConnection*)hDbc, (SQLWCHAR *)value,
										stringLength == SQL_NTS ? SQL_NTS : stringLength / (int)sizeof(SQLWCHAR) );

			return reportErrors( hDbc, [&]
			{
				return ((OdbcConnection*) hDbc)->sqlSetConnectAttr( attribute,
															(SQLPOINTER)(SQLCHAR*)Value, Value.getLength() );
			} );
		}
	}

	if ( stringLength <= SQL_LEN_BINARY_ATTR_OFFSET )
		stringLength = -stringLength + SQL_LEN_BINARY_ATTR_OFFSET;

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlSetConnectAttr( attribute, value, stringLength );
	} );
}

///// SQLSetDescFieldW /////

SQLRETURN SQL_API SQLSetDescFieldW( SQLHDESC hDesc,
								   SQLSMALLINT recNumber, SQLSMALLINT fieldIdentifier,
								   SQLPOINTER value, SQLINTEGER bufferLength )
{
	TRACE ("SQLSetDescFieldW");
	GUARD_HDESC( hDesc );

	switch ( fieldIdentifier )
	{
	case SQL_DESC_BASE_COLUMN_NAME:
	case SQL_DESC_BASE_TABLE_NAME:
	case SQL_DESC_CATALOG_NAME:
	case SQL_DESC_LABEL:
	case SQL_DESC_LITERAL_PREFIX:
	case SQL_DESC_LITERAL_SUFFIX:
	case SQL_DESC_LOCAL_TYPE_NAME:
	case SQL_DESC_NAME:
	case SQL_DESC_SCHEMA_NAME:
	case SQL_DESC_TABLE_NAME:
	case SQL_DESC_TYPE_NAME:

		if ( bufferLength > 0 || bufferLength == SQL_NTS )
		{
			int len;
			
			if ( bufferLength == SQL_NTS )
				len = SQL_NTS;
			else
				len = bufferLength / sizeof(SQLWCHAR);

			WideInput Value( GETCONNECT_DESC( hDesc ), (SQLWCHAR *)value, len );

			return reportErrors( hDesc, [&]
			{
				return ((OdbcDesc*) hDesc)->sqlSetDescField( recNumber, fieldIdentifier,
														(SQLPOINTER)(SQLCHAR*)Value, Value.getLength() );
			} );
		}
	}

	return reportErrors( hDesc, [&]
	{
		return ((OdbcDesc*) hDesc)->sqlSetDescField( recNumber, fieldIdentifier,
													value, bufferLength );
	} );
}

///// SQLSetStmtAttrW /////

SQLRETURN SQL_API SQLSetStmtAttrW( SQLHSTMT hStmt, SQLINTEGER attribute,
								  SQLPOINTER value, SQLINTEGER stringLength )
{
	TRACE ("SQLSetStmtAttrW");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlSetStmtAttr( attribute, value, stringLength );
	} );
}
