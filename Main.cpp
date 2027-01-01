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
 *
 *
 *
 *	2003-03-24	main.cpp
 *				Contributed by Roger Gammans
 *				Fix SQLError prototype to match the prototype
 *				in the sql.h header file. This stops g++ 
 *				generating SQLError as a C++ name-mangled 
 *				entry point. A C function entry is used 
 *				allowing correct binding to the driver manager.
 *
 *	2002-10-11	main.cpp
 *				Contributed by C G Alvarez
 *              Implement SQLNumParams()
 *
 *	2002-10-11	main.cpp
 *				Contributed by C G Alvarez
 *              Implement SQLTablePrivileges()
 *
 *  2002-10-11  main.cpp
 *				Contributed by C G Alvarez
 *				Implement SQLColumnPrivileges()
 *
 *	2002-10-11	main.cpp
 *				Contributed by C G Alvarez
 *              Implement SQLGetDescField()
 *
 *  2002-08-02  main.cpp
 *				Contributed by C G Alvarez
 *				Implement SQLGetEnvAttr()
 *
 *
 *	2002-07-02	main.cpp
 *				Contributed by C G Alvarez
 *				Mapped calls to SQLGetConnectOption to SQLGetConnectAttr
 *				Mapped calls SQLGetStmtOption to SQLGetStmtAttr
 *				Mapped calls SQLSetStmtOption to SQLSetStmtAttr

 *
 *	2002-04-30  main.cpp
 *				Added suggestions by Carlos G Alvarez 
 *				o Test for logfile before trying to close it.
 *				o Changed parameter types for SQLSetConnectOption
 *	
 */

#ifdef _WINDOWS
#include <windows.h>
#endif
#include <functional>
#include <utility>
#include <stdio.h>
#include <locale.h>
#include "OdbcJdbc.h"
#include "OdbcEnv.h"
#include "OdbcConnection.h"
#include "OdbcStatement.h"
#include "SafeEnvThread.h"
#include "Main.h"

#ifdef LOGGING
FILE	*logFile = NULL;
void logMsg (const char *msg)
{
	if (!logFile)
		logFile = fopen( LOG_FILE, "a+" );
	if (!logFile)
		OutputDebugString ("log file create failed\n");
	else
	{
		fputs (msg, logFile);
		OutputDebugString (msg);
	}
}
#endif
		
void notYetImplemented (const char *msg)
{
    LOG_MSG (msg);
}

void trace (const char *msg)
{
    LOG_MSG(msg);
}

using namespace OdbcJdbcLibrary;

#ifdef _WINDOWS
HINSTANCE m_hInstance = NULL;
UINT codePage = CP_ACP;

namespace OdbcJdbcLibrary {

#if _MSC_VER > 1000
void clearAtlResource();
#endif // _MSC_VER > 1000
void initCodePageTranslate(  int userLCID );

};

BOOL APIENTRY DllMainSetup(  HINSTANCE hinstDLL, DWORD fdwReason, LPVOID );

BOOL APIENTRY DllMain(  HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved )
{
	if ( fdwReason == DLL_PROCESS_ATTACH )
	{
		m_hInstance = hinstDLL;
		codePage = GetACP();
		initCodePageTranslate( GetUserDefaultLCID() );
		setlocale( LC_ALL, ".ACP" );
	}
	else if ( fdwReason == DLL_PROCESS_DETACH )
	{
#if _MSC_VER > 1000
		clearAtlResource();
#endif // _MSC_VER > 1000
	}

	DllMainSetup( hinstDLL, fdwReason, lpvReserved );

    return TRUE;
}
#endif

static SQLRETURN __SQLAllocHandle( SQLSMALLINT handleType, SQLHANDLE inputHandle, 
								SQLHANDLE *outputHandle )
{
	TRACE ("__SQLAllocHandle");

	if ( handleType == SQL_HANDLE_ENV )
	{
		if ( inputHandle != SQL_NULL_HANDLE || outputHandle == NULL)
			return SQL_ERROR;

		// Without an environment nothing can hold a message
		*outputHandle = SQL_NULL_HANDLE;
		try
		{
			*outputHandle = (SQLHANDLE)new OdbcEnv;
		}
		catch ( const std::exception & )
		{
			return SQL_ERROR;
		}

		return SQL_SUCCESS;
	}

	OdbcObject *object = (OdbcObject*)inputHandle;

	if ( outputHandle == NULL )
		return object->sqlReturn (SQL_ERROR, "HY009", "Invalid use of null pointer");

	return reportErrors( inputHandle, [&]
	{
		return object->allocHandle( handleType, outputHandle );
	} );
}

///// SQLAllocConnect /////	ODBC 1.0	///// Deprecated

SQLRETURN SQL_API SQLAllocConnect( SQLHENV hEnv, SQLHDBC *hDbc )
{
	TRACE ("SQLAllocConnect");
	GUARD_ENV( hEnv );

	return __SQLAllocHandle( SQL_HANDLE_DBC, hEnv, hDbc );
}

///// SQLAllocEnv /////		ODBC 1.0	///// Deprecated

SQLRETURN SQL_API SQLAllocEnv( SQLHENV *hEnv )
{
	TRACE ("SQLAllocEnv");
	GUARD;

	return __SQLAllocHandle( SQL_HANDLE_ENV, SQL_NULL_HANDLE, hEnv );
}

///// SQLAllocStmt /////	ODBC 1.0	///// Deprecated

SQLRETURN SQL_API SQLAllocStmt( SQLHDBC hDbc, SQLHSTMT *hStmt )
{
	TRACE ("SQLAllocStmt");
	GUARD_HDBC_ALWAYS( hDbc );

	return __SQLAllocHandle( SQL_HANDLE_STMT, hDbc, hStmt );
}

///// SQLBindCol /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLBindCol( SQLHSTMT hStmt, SQLUSMALLINT columnNumber, 
						   SQLSMALLINT targetType, SQLPOINTER targetValue, 
						   SQLLEN bufferLength, SQLLEN *strLen_or_Ind )
{
	TRACE ("SQLBindCol");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlBindCol( columnNumber, targetType, targetValue, 
													bufferLength, strLen_or_Ind );
	} );
}

static SQLRETURN cancelStatement( SQLHSTMT hStmt )
{
	OdbcStatement *statement = (OdbcStatement*) hStmt;
	SQLRETURN ret = statement->sqlCancel();

	if ( !statement->isBusy() && statement->hasOutputStream() )
	{
		// The rest of the streamed parameters is given up. That ends the transaction, so
		// this waits for its turn, unlike the cancel itself.
		LOCK_HSTMT( hStmt );
		if ( statement->hasOutputStream() )
			return statement->sqlFreeStmt( SQL_CLOSE );
	}

	return ret;
}

///// SQLCancel /////	ODBC 1.0	///// Deprecated

SQLRETURN SQL_API SQLCancel( SQLHSTMT hStmt )
{
	TRACE ("SQLCancel");
	CHECK_HANDLE( hStmt );	// no lock: another thread may be executing

	return reportErrors( hStmt, [&] { return cancelStatement( hStmt ); } );
}

///// SQLCancelHandle /////	ODBC 3.8	///// ODBC

#ifndef SQL_API_SQLCANCELHANDLE		// older headers of unixODBC
extern "C" SQLRETURN SQL_API SQLCancelHandle( SQLSMALLINT handleType, SQLHANDLE handle );
#endif

SQLRETURN SQL_API SQLCancelHandle( SQLSMALLINT handleType, SQLHANDLE handle )
{
	TRACE ("SQLCancelHandle");
	CHECK_HANDLE( handle );	// no lock: another thread may be executing

	switch ( handleType )
	{
	case SQL_HANDLE_STMT:
		return reportErrors( handle, [&] { return cancelStatement( handle ); } );

	case SQL_HANDLE_DBC:
		// Firebird can't stop an attempt to connect, but the connection is closed again as
		// soon as there is one. A commit or rollback must not be left half done. That is no
		// error: success only says that the request was processed. It never stops a
		// statement of the connection.
		if ( ((OdbcConnection*) handle)->asyncCall.isPending() )
			((OdbcConnection*) handle)->asyncCall.cancel();
		return SQL_SUCCESS;
	}

	return SQL_INVALID_HANDLE;
}

///// SQLColAttributes /////	ODBC 1.0	///// Deprecated

SQLRETURN SQL_API SQLColAttributes( SQLHSTMT hStmt, SQLUSMALLINT columnNumber,
								 SQLUSMALLINT fieldIdentifier, SQLPOINTER characterAttribute,
								 SQLSMALLINT bufferLength, SQLSMALLINT *stringLength,
								 SQLLEN *numericAttribute )
{
	TRACE("SQLColAttributes");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlColAttribute( columnNumber, fieldIdentifier,
														characterAttribute, bufferLength,
														stringLength, numericAttribute );
	} );
}

///// SQLConnect /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLConnect( SQLHDBC hDbc,
						   SQLCHAR *serverName, SQLSMALLINT nameLength1,
						   SQLCHAR *userName, SQLSMALLINT nameLength2,
						   SQLCHAR *authentication, SQLSMALLINT nameLength3 )
{
	TRACE ("SQLConnect");

	const bool copy = copiesConnectText( hDbc );
	InputText ServerName( copy, serverName, nameLength1 );
	InputText UserName( copy, userName, nameLength2 );
	InputText Authentication( copy, authentication, nameLength3 );

	SQLRETURN ret = runConnection( hDbc, SQL_API_SQLCONNECT, true, [=]() mutable
	{
		LOCK_HDBC( hDbc );
		return ((OdbcConnection*) hDbc)->sqlConnect( ServerName, nameLength1, UserName,
												nameLength2, Authentication, nameLength3 );
	} );
	LOG_PRINT(( logFile, 
				"SQLConnect            : Line %d\n"
				"   +status            : %d\n"
				"   +hDbc              : %p\n"
				"   +serverName        : %s\n"
				"   +userName          : %s\n"
				"   +authentication    : %s\n\n",
					__LINE__,
					ret,
					hDbc,
					serverName ? serverName : (SQLCHAR*)"",
					userName ? userName : (SQLCHAR*)"",
					authentication ? authentication : (SQLCHAR*)"" ));
	return ret;
}

///// SQLDescribeCol /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLDescribeCol( SQLHSTMT hStmt, SQLUSMALLINT columnNumber,
							   SQLCHAR *columnName, SQLSMALLINT bufferLength, 
							   SQLSMALLINT *nameLength, SQLSMALLINT *dataType, 
							   SQLULEN *columnSize, SQLSMALLINT *decimalDigits,
							   SQLSMALLINT *nullable )
{
	TRACE ("SQLDescribeCol");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlDescribeCol( columnNumber, columnName, bufferLength, 
													nameLength, dataType, columnSize, decimalDigits,
													nullable );
	} );
}

///// SQLDisconnect /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLDisconnect( SQLHDBC hDbc )
{
	TRACE ("SQLDisconnect");

	return runConnection( hDbc, SQL_API_SQLDISCONNECT, true, [=]()
	{
		// Not the lock of the environment: a long statement would block every other connection
		LOCK_HDBC( hDbc );
		return ((OdbcConnection*) hDbc)->sqlDisconnect();
	} );
}

///// SQLError /////	ODBC 1.0	///// Deprecated

SQLRETURN SQL_API SQLError( SQLHENV hEnv,
						   SQLHDBC hDbc, SQLHSTMT hStmt,
						   SQLCHAR *sqlState, SQLINTEGER *nativeErrorCode,
						   SQLCHAR *msgBuffer, SQLSMALLINT msgBufferLength,
						   SQLSMALLINT *msgLength )
{
	TRACE("SQLError");

	if ( hStmt )
	{
		return readDiagnostics( SQL_HANDLE_STMT, hStmt, [=]( OdbcObject *object )
		{
			return object->sqlError( sqlState, nativeErrorCode, msgBuffer, msgBufferLength, msgLength );
		} );
	}
	if ( hDbc )
	{
		return readDiagnostics( SQL_HANDLE_DBC, hDbc, [=]( OdbcObject *object )
		{
			return object->sqlError( sqlState, nativeErrorCode, msgBuffer, msgBufferLength, msgLength );
		} );
	}
	if ( hEnv )
		return ((OdbcEnv*)hEnv)->sqlError( sqlState, nativeErrorCode, msgBuffer, 
													msgBufferLength, msgLength );

	return SQL_INVALID_HANDLE;
}

///// SQLExecDirect /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLExecDirect( SQLHSTMT hStmt, SQLCHAR *statementText, SQLINTEGER textLength )
{
	TRACE ("SQLExecDirect");

	InputText StatementText( copiesText( hStmt ), statementText, textLength );

	return runStatement( hStmt, SQL_API_SQLEXECDIRECT, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlExecDirect( StatementText, StatementText.getLength() );
	} );
}

///// SQLExecute /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLExecute( SQLHSTMT hStmt )
{
	TRACE("SQLExecute");

	return runStatement( hStmt, SQL_API_SQLEXECUTE, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlExecute();
	} );
}

///// SQLFetch /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLFetch( SQLHSTMT hStmt )
{
	TRACE ("SQLFetch");

	return runStatement( hStmt, SQL_API_SQLFETCH, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlFetch();
	} );
}

///// SQLFreeConnect /////	ODBC 1.0	///// Deprecated

SQLRETURN SQL_API SQLFreeConnect( SQLHDBC hDbc )
{
	TRACE ("SQLFreeconnect");
	CHECK_HANDLE( hDbc );
	REFUSE_BUSY( (OdbcConnection*) hDbc );

	OdbcConnection *connection = (OdbcConnection*) hDbc;
	OdbcEnv *env = connection->env;

	// Environment lock protects the connection list (the destructor unlinks the
	// connection via env->connectionClosed). The connection lock excludes any
	// concurrent operation on this connection: we acquire it, then release only
	// the connection lock before deleting, so no held mutex is destroyed. The
	// environment lock stays held through the delete so the unlink happens
	// under it.
	{
		SafeEnvThread envGuard (env);
		connection->Lock();
		connection->UnLock();
		delete connection;
	}

	return SQL_SUCCESS;
}

///// SQLFreeEnv /////	ODBC 3.0	///// ISO 92

SQLRETURN SQL_API SQLFreeEnv( SQLHENV hEnv )
{
	TRACE ("SQLFreeEnv");
	CHECK_HANDLE( hEnv );

	delete (OdbcEnv*) hEnv;
	return SQL_SUCCESS;
}

///// SQLFreeStmt /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLFreeStmt( SQLHSTMT hStmt, SQLUSMALLINT option )
{
	TRACE ("SQLFreeStmt");
	GUARD_HSTMT( hStmt );

	if ( option == SQL_DROP )
	{
		delete (OdbcStatement*) hStmt;
		return SQL_SUCCESS;
	}

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlFreeStmt( option );
	} );
}

///// SQLGetCursorName /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLGetCursorName( SQLHSTMT hStmt, SQLCHAR *cursorName,
								 SQLSMALLINT bufferLength,  SQLSMALLINT *nameLength )
{
	TRACE ("SQLGetCursorName called\n");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlGetCursorName( cursorName, bufferLength, nameLength );
	} );
}

///// SQLNumResultCols /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLNumResultCols( SQLHSTMT hStmt, SQLSMALLINT *columnCount )
{
	TRACE ("SQLNumResultCols");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlNumResultCols( columnCount );
	} );
}

///// SQLPrepare /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLPrepare( SQLHSTMT hStmt,
           SQLCHAR *statementText, SQLINTEGER textLength )
{
	TRACE ("SQLPrepare");
	

	InputText StatementText( copiesText( hStmt ), statementText, textLength );

	return runStatement( hStmt, SQL_API_SQLPREPARE, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlPrepare( StatementText, StatementText.getLength() );
	} );
}

///// SQLRowCount /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLRowCount( SQLHSTMT hStmt, SQLLEN* rowCount )
{
	TRACE ("SQLRowCount");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlRowCount( rowCount );
	} );
}

///// SQLSetCursorName /////	ODBC 1.0	///// ISO 92

SQLRETURN SQL_API SQLSetCursorName( SQLHSTMT hStmt, SQLCHAR *cursorName,
								 SQLSMALLINT nameLength )
{
	TRACE ("SQLSetCursorName");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlSetCursorName( cursorName, nameLength );
	} );
}

///// SQLSetParam ///// Deprecated in 2.0

SQLRETURN SQL_API SQLSetParam( SQLHSTMT hStmt,
						   SQLUSMALLINT parameterNumber, SQLSMALLINT valueType,
						   SQLSMALLINT parameterType, SQLULEN lengthPrecision,
						   SQLSMALLINT parameterScale, SQLPOINTER parameterValue,
						   SQLLEN *strLen_or_Ind )
{
	TRACE ("SQLSetParam");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlSetParam( parameterNumber, valueType,
														parameterType, lengthPrecision,
														parameterScale, parameterValue,
														strLen_or_Ind );
	} );
}

// SQLTransact can't call SQLEndTran, because outside Windows the name can mean the function of
// the driver manager, which doesn't know the handles of the driver
static SQLRETURN endTransaction( SQLHDBC hDbc, SQLSMALLINT completionType )
{
	return runConnection( hDbc, SQL_API_SQLENDTRAN, true, [=]()
	{
		LOCK_HDBC( hDbc );
		return ((OdbcConnection*) hDbc)->sqlEndTran( completionType );
	} );
}

///// SQLTransact /////

SQLRETURN SQL_API SQLTransact( SQLHENV hEnv, SQLHDBC hDbc,
							SQLUSMALLINT completionType )
{
	TRACE ("SQLTransact");

	// With both handles only the connection is meant
	if ( hDbc != SQL_NULL_HDBC )
	{
		return endTransaction( hDbc, completionType );
	}

	GUARD_ENV( hEnv );
	return reportErrors( hEnv, [&]
	{
		return ((OdbcEnv*) hEnv)->sqlEndTran( completionType );
	} );
}

///// SQLColumns /////

SQLRETURN SQL_API SQLColumns( SQLHSTMT hStmt,
						   SQLCHAR *catalogName, SQLSMALLINT nameLength1,
						   SQLCHAR *schemaName, SQLSMALLINT nameLength2,
						   SQLCHAR *tableName, SQLSMALLINT nameLength3,
						   SQLCHAR *columnName, SQLSMALLINT nameLength4 )
{
	TRACE ("SQLColumns");

	InputText CatalogName( copiesText( hStmt ), catalogName, nameLength1 );
	InputText SchemaName( copiesText( hStmt ), schemaName, nameLength2 );
	InputText TableName( copiesText( hStmt ), tableName, nameLength3 );
	InputText ColumnName( copiesText( hStmt ), columnName, nameLength4 );

	return runStatement( hStmt, SQL_API_SQLCOLUMNS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlColumns( CatalogName, CatalogName.getLength(),
													   SchemaName, SchemaName.getLength(),
													   TableName, TableName.getLength(),
													   ColumnName, ColumnName.getLength() );
	} );
}

///// SQLDriverConnect /////

SQLRETURN SQL_API SQLDriverConnect( SQLHDBC hDbc, SQLHWND hWnd, SQLCHAR *szConnStrIn,
									SQLSMALLINT cbConnStrIn, SQLCHAR *szConnStrOut,
									SQLSMALLINT cbConnStrOutMax, SQLSMALLINT *pcbConnStrOut,
									SQLUSMALLINT fDriverCompletion )
{
	TRACE ("SQLDriverConnect");

	InputText ConnStrIn( copiesConnectText( hDbc ), szConnStrIn, cbConnStrIn );

	// A dialog belongs into the thread of the program
	SQLRETURN ret = runConnection( hDbc, SQL_API_SQLDRIVERCONNECT, fDriverCompletion == SQL_DRIVER_NOPROMPT, [=]() mutable
	{
		LOCK_HDBC( hDbc );
		return ((OdbcConnection*) hDbc)->sqlDriverConnect( hWnd, ConnStrIn, cbConnStrIn,
													szConnStrOut, cbConnStrOutMax, pcbConnStrOut,
													fDriverCompletion );
	} );
	LOG_PRINT(( logFile, 
				"SQLDriverConnect   : Line %d\n"
				"   +status         : %d\n"
				"   +hDbc           : %p\n"
				"   +szConnStrIn    : %s\n"
				"   +szConnStrOut   : %s\n\n",
					__LINE__,
					ret,
					hDbc,
					szConnStrIn ? szConnStrIn : (SQLCHAR*)"",
					szConnStrOut ? szConnStrOut : (SQLCHAR*)"" ));

	return ret;
}

///// SQLGetConnectOption /////  Level 1	///// Deprecated

SQLRETURN SQL_API SQLGetConnectOption( SQLHDBC hDbc, SQLUSMALLINT option, SQLPOINTER value )
{
	TRACE ("SQLGetConnectOption");
	GUARD_HDBC( hDbc );

	int bufferLength;

	switch ( option )
	{
	case SQL_ATTR_CURRENT_CATALOG:
	case SQL_ATTR_TRACEFILE:
	case SQL_ATTR_TRANSLATE_LIB:
		bufferLength = SQL_MAX_OPTION_STRING_LENGTH;
		break;
	default:
		bufferLength = 0;
	}

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlGetConnectAttr( option, value, bufferLength, NULL);
	} );
}

///// SQLGetData /////

SQLRETURN SQL_API SQLGetData( SQLHSTMT hStmt, SQLUSMALLINT columnNumber,
							 SQLSMALLINT targetType, SQLPOINTER targetValue,
							 SQLLEN bufferLength, SQLLEN *strLen_or_Ind )
{
	TRACE ("SQLGetData");

	return runStatement( hStmt, SQL_API_SQLGETDATA, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlGetData( columnNumber, targetType, targetValue,
														bufferLength, strLen_or_Ind );
	} );
}

///// SQLGetFunctions /////

SQLRETURN SQL_API SQLGetFunctions( SQLHDBC hDbc, SQLUSMALLINT functionId,
								  SQLUSMALLINT *supported )
{
	TRACE ("SQLGetFunctions");
	GUARD_HDBC_ALWAYS( hDbc );

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlGetFunctions( functionId, supported );
	} );
}

///// SQLGetInfo /////

SQLRETURN SQL_API SQLGetInfo( SQLHDBC hDbc, SQLUSMALLINT infoType, SQLPOINTER infoValue,
								SQLSMALLINT bufferLength, SQLSMALLINT *stringLength )
{
	TRACE ("SQLGetInfo");
	GUARD_HDBC( hDbc );

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlGetInfo( infoType, infoValue,
														bufferLength, stringLength );
	} );
}

///// SQLGetStmtOption /////  Level 1

SQLRETURN SQL_API SQLGetStmtOption( SQLHSTMT hStmt, SQLUSMALLINT option, SQLPOINTER value )
{
	TRACE ("SQLGetStmtOption");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlGetStmtAttr( option, value, 0, NULL );
	} );
}

///// SQLGetTypeInfo /////

SQLRETURN SQL_API SQLGetTypeInfo( SQLHSTMT hStmt, SQLSMALLINT dataType )
{
	TRACE ("SQLGetTypeInfo");

	return runStatement( hStmt, SQL_API_SQLGETTYPEINFO, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlGetTypeInfo( dataType );
	} );
}

///// SQLParamData /////

SQLRETURN SQL_API SQLParamData( SQLHSTMT hStmt, SQLPOINTER *value )
{
	TRACE("SQLParamData");

	return runStatement( hStmt, SQL_API_SQLPARAMDATA, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlParamData( value );
	} );
}

///// SQLPutData /////

SQLRETURN SQL_API SQLPutData( SQLHSTMT hStmt, SQLPOINTER data, SQLLEN strLen_or_Ind ) 
{
	TRACE ("SQLPutData");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlPutData( data, strLen_or_Ind );
	} );
}


///// SQLSetConnectOption /////  Level 1	///// Deprecated

SQLRETURN SQL_API SQLSetConnectOption( SQLHDBC hDbc, SQLUSMALLINT option, SQLULEN value )
{
	TRACE ("SQLSetConnectOption");
	GUARD_HDBC( hDbc );

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlSetConnectAttr( option, (SQLPOINTER)value, 0 );
	} );
}


///// SQLSetStmtOption ///// Deprecated

SQLRETURN SQL_API SQLSetStmtOption( SQLHSTMT hStmt, SQLUSMALLINT option, SQLULEN value )
{
	TRACE ("SQLSetStmtOption");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlSetStmtAttr( option, (SQLPOINTER)value, 0);
	} );
}

///// SQLSpecialColumns /////

SQLRETURN SQL_API SQLSpecialColumns( SQLHSTMT hStmt, SQLUSMALLINT identifierType,
									SQLCHAR *catalogName, SQLSMALLINT nameLength1,
									SQLCHAR *schemaName, SQLSMALLINT nameLength2,
									SQLCHAR *tableName, SQLSMALLINT nameLength3,
									SQLUSMALLINT scope, SQLUSMALLINT nullable )
{
	TRACE ("SQLSpecialColumns");

	InputText CatalogName( copiesText( hStmt ), catalogName, nameLength1 );
	InputText SchemaName( copiesText( hStmt ), schemaName, nameLength2 );
	InputText TableName( copiesText( hStmt ), tableName, nameLength3 );

	return runStatement( hStmt, SQL_API_SQLSPECIALCOLUMNS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlSpecialColumns( identifierType,
															CatalogName, CatalogName.getLength(),
															SchemaName, SchemaName.getLength(),
															TableName, TableName.getLength(),
															scope, nullable);
	} );
}

///// SQLStatistics /////

SQLRETURN SQL_API SQLStatistics( SQLHSTMT hStmt,
								SQLCHAR *catalogName, SQLSMALLINT nameLength1,
								SQLCHAR *schemaName, SQLSMALLINT nameLength2,
								SQLCHAR *tableName, SQLSMALLINT nameLength3,
								SQLUSMALLINT unique, SQLUSMALLINT reserved )
{
	TRACE ("SQLStatistics");

	InputText CatalogName( copiesText( hStmt ), catalogName, nameLength1 );
	InputText SchemaName( copiesText( hStmt ), schemaName, nameLength2 );
	InputText TableName( copiesText( hStmt ), tableName, nameLength3 );

	return runStatement( hStmt, SQL_API_SQLSTATISTICS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlStatistics( CatalogName, CatalogName.getLength(),
														SchemaName, SchemaName.getLength(),
														TableName, TableName.getLength(),
														unique, reserved );
	} );
}

///// SQLTables /////

SQLRETURN SQL_API SQLTables( SQLHSTMT hStmt,
							SQLCHAR *catalogName, SQLSMALLINT nameLength1,
							SQLCHAR *schemaName, SQLSMALLINT nameLength2,
							SQLCHAR *tableName, SQLSMALLINT nameLength3,
							SQLCHAR *tableType, SQLSMALLINT nameLength4 )
{
	TRACE ("SQLTables");

	InputText CatalogName( copiesText( hStmt ), catalogName, nameLength1 );
	InputText SchemaName( copiesText( hStmt ), schemaName, nameLength2 );
	InputText TableName( copiesText( hStmt ), tableName, nameLength3 );
	InputText TableType( copiesText( hStmt ), tableType, nameLength4 );

	return runStatement( hStmt, SQL_API_SQLTABLES, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlTables( CatalogName, CatalogName.getLength(),
													SchemaName, SchemaName.getLength(),
													TableName, TableName.getLength(),
													TableType, TableType.getLength() );
	} );
}

///// SQLBrowseConnect /////

SQLRETURN SQL_API SQLBrowseConnect( SQLHDBC hDbc,
									SQLCHAR *szConnStrIn, SQLSMALLINT cbConnStrIn,
									SQLCHAR *szConnStrOut, SQLSMALLINT cbConnStrOutMax,
									SQLSMALLINT *pcbConnStrOut )
{
	TRACE ("SQLBrowseConnect");

	InputText ConnStrIn( copiesConnectText( hDbc ), szConnStrIn, cbConnStrIn );

	return runConnection( hDbc, SQL_API_SQLBROWSECONNECT, true, [=]() mutable
	{
		LOCK_HDBC( hDbc );
		return ((OdbcConnection*) hDbc)->sqlBrowseConnect( ConnStrIn, cbConnStrIn,
														szConnStrOut, cbConnStrOutMax,
														pcbConnStrOut );
	} );
}

///// SQLDataSources /////

SQLRETURN SQL_API SQLDataSources( SQLHENV hEnv,
								SQLUSMALLINT direction, SQLCHAR *serverName,
								SQLSMALLINT bufferLength1, SQLSMALLINT *nameLength1,
								SQLCHAR *description, SQLSMALLINT bufferLength2,
								SQLSMALLINT *nameLength2 )
{
	TRACE ("SQLDataSources");
	GUARD_ENV( hEnv );

	return reportErrors( hEnv, [&]
	{
		return ((OdbcEnv*)hEnv)->sqlDataSources( direction, serverName,
												bufferLength1, nameLength1, description,
												bufferLength2, nameLength2 );
	} );
}

///// SQLDescribeParam /////

SQLRETURN SQL_API SQLDescribeParam( SQLHSTMT hStmt, SQLUSMALLINT iPar,
									SQLSMALLINT *pfSqlType, SQLULEN *pcbParamDef,
									SQLSMALLINT *pibScale, SQLSMALLINT *pfNullable )

{
	TRACE("SQLDescribeParam");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlDescribeParam( iPar, pfSqlType, pcbParamDef,
															pibScale, pfNullable );
	} );
}

///// SQLExtendedFetch /////

SQLRETURN SQL_API SQLExtendedFetch( SQLHSTMT hStmt, SQLUSMALLINT fFetchType,
									SQLLEN iRow, SQLULEN *pcRow, SQLUSMALLINT *rgfRowStatus )
{
	TRACE ("SQLExtendedFetch");

	return runStatement( hStmt, SQL_API_SQLEXTENDEDFETCH, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlExtendedFetch( fFetchType, iRow, pcRow, rgfRowStatus );
	} );
}

///// SQLForeignKeys /////

SQLRETURN SQL_API SQLForeignKeys( SQLHSTMT hStmt,
									SQLCHAR *szPkCatalogName, SQLSMALLINT cbPkCatalogName,
									SQLCHAR *szPkSchemaName, SQLSMALLINT cbPkSchemaName,
									SQLCHAR *szPkTableName, SQLSMALLINT cbPkTableName,
									SQLCHAR *szFkCatalogName, SQLSMALLINT cbFkCatalogName,
									SQLCHAR *szFkSchemaName, SQLSMALLINT cbFkSchemaName,
									SQLCHAR *szFkTableName, SQLSMALLINT cbFkTableName )
{
	TRACE ("SQLForeignKeys");

	InputText PkCatalogName( copiesText( hStmt ), szPkCatalogName, cbPkCatalogName );
	InputText PkSchemaName( copiesText( hStmt ), szPkSchemaName, cbPkSchemaName );
	InputText PkTableName( copiesText( hStmt ), szPkTableName, cbPkTableName );
	InputText FkCatalogName( copiesText( hStmt ), szFkCatalogName, cbFkCatalogName );
	InputText FkSchemaName( copiesText( hStmt ), szFkSchemaName, cbFkSchemaName );
	InputText FkTableName( copiesText( hStmt ), szFkTableName, cbFkTableName );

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

///// SQLMoreResults /////

SQLRETURN SQL_API SQLMoreResults( SQLHSTMT hStmt )
{
	TRACE("SQLMoreResults");

	return runStatement( hStmt, SQL_API_SQLMORERESULTS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlMoreResults();
	} );
}

///// SQLNativeSql /////

SQLRETURN SQL_API SQLNativeSql( SQLHDBC hDbc,
								SQLCHAR *szSqlStrIn, SQLINTEGER cbSqlStrIn,
								SQLCHAR *szSqlStr, SQLINTEGER cbSqlStrMax,
								SQLINTEGER *pcbSqlStr )
{
	TRACE ("SQLNativeSql");
	GUARD_HDBC( hDbc );

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlNativeSql( szSqlStrIn, cbSqlStrIn,
														szSqlStr, cbSqlStrMax, pcbSqlStr );
	} );
}

///// SQLNumParams /////

SQLRETURN SQL_API SQLNumParams( SQLHSTMT hStmt, SQLSMALLINT *pcPar )
{
	TRACE("SQLMoreResults");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlNumParams( pcPar );
	} );
}

///// SQLParamOptions /////

SQLRETURN SQL_API SQLParamOptions( SQLHSTMT hStmt, SQLULEN cRow, SQLULEN *piRow )
{
	TRACE("SQLParamOptions");
	GUARD_HSTMT( hStmt );

	((OdbcStatement*) hStmt)->sqlSetStmtAttr( SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)cRow, 0 );
	((OdbcStatement*) hStmt)->sqlSetStmtAttr( SQL_ATTR_PARAMS_PROCESSED_PTR, (SQLPOINTER)piRow, 0 );

	return SQL_SUCCESS;
}

///// SQLPrimaryKeys /////

SQLRETURN SQL_API SQLPrimaryKeys( SQLHSTMT hStmt, 
								SQLCHAR *szCatalogName, SQLSMALLINT cbCatalogName,
								SQLCHAR *szSchemaName, SQLSMALLINT cbSchemaName,
								SQLCHAR *szTableName, SQLSMALLINT cbTableName )
{
	TRACE ("SQLPrimaryKeys");

	InputText CatalogName( copiesText( hStmt ), szCatalogName, cbCatalogName );
	InputText SchemaName( copiesText( hStmt ), szSchemaName, cbSchemaName );
	InputText TableName( copiesText( hStmt ), szTableName, cbTableName );

	return runStatement( hStmt, SQL_API_SQLPRIMARYKEYS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlPrimaryKeys( CatalogName, CatalogName.getLength(),
														SchemaName, SchemaName.getLength(),
														TableName, TableName.getLength() );
	} );
}

///// SQLProcedureColumns /////

SQLRETURN SQL_API SQLProcedureColumns( SQLHSTMT hStmt,
									SQLCHAR *szCatalogName,
									SQLSMALLINT cbCatalogName,
									SQLCHAR *szSchemaName,
									SQLSMALLINT cbSchemaName,
									SQLCHAR *szProcName,
									SQLSMALLINT cbProcName,
									SQLCHAR *szColumnName,
									SQLSMALLINT cbColumnName )
{
	TRACE ("SQLProcedureColumns");

	InputText CatalogName( copiesText( hStmt ), szCatalogName, cbCatalogName );
	InputText SchemaName( copiesText( hStmt ), szSchemaName, cbSchemaName );
	InputText ProcName( copiesText( hStmt ), szProcName, cbProcName );
	InputText ColumnName( copiesText( hStmt ), szColumnName, cbColumnName );

	return runStatement( hStmt, SQL_API_SQLPROCEDURECOLUMNS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlProcedureColumns( CatalogName, CatalogName.getLength(),
																SchemaName, SchemaName.getLength(),
																ProcName, ProcName.getLength(),
																ColumnName, ColumnName.getLength() );
	} );
}

///// SQLProcedures /////

SQLRETURN SQL_API SQLProcedures( SQLHSTMT hStmt,
								SQLCHAR *szCatalogName, SQLSMALLINT cbCatalogName,
								SQLCHAR *szSchemaName, SQLSMALLINT cbSchemaName,
								SQLCHAR *szProcName, SQLSMALLINT cbProcName )
{
	TRACE ("SQLProcedures");

	InputText CatalogName( copiesText( hStmt ), szCatalogName, cbCatalogName );
	InputText SchemaName( copiesText( hStmt ), szSchemaName, cbSchemaName );
	InputText ProcName( copiesText( hStmt ), szProcName, cbProcName );

	return runStatement( hStmt, SQL_API_SQLPROCEDURES, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlProcedures( CatalogName, CatalogName.getLength(),
														SchemaName, SchemaName.getLength(),
														ProcName, ProcName.getLength() );
	} );
}

///// SQLSetPos /////

SQLRETURN SQL_API SQLSetPos( SQLHSTMT hStmt, SQLSETPOSIROW iRow,
								SQLUSMALLINT fOption, SQLUSMALLINT fLock )
{
	TRACE ("SQLSetPos");

	return runStatement( hStmt, SQL_API_SQLSETPOS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlSetPos( iRow, fOption, fLock );
	} );
}

///// SQLSetScrollOptions /////

SQLRETURN SQL_API SQLSetScrollOptions( SQLHSTMT hStmt, SQLUSMALLINT fConcurrency,
										SQLLEN crowKeyset, SQLUSMALLINT crowRowset)
{
	TRACE ("SQLSetScrollOptions");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlSetScrollOptions( fConcurrency, crowKeyset, crowRowset );
	} );
}

///// SQLTablePrivileges /////

SQLRETURN SQL_API SQLTablePrivileges( SQLHSTMT hStmt,
										SQLCHAR *szCatalogName, SQLSMALLINT cbCatalogName,
										SQLCHAR *szSchemaName, SQLSMALLINT cbSchemaName,
										SQLCHAR *szTableName, SQLSMALLINT cbTableName )

{
	TRACE ("SQLTablePrivileges");

	InputText CatalogName( copiesText( hStmt ), szCatalogName, cbCatalogName );
	InputText SchemaName( copiesText( hStmt ), szSchemaName, cbSchemaName );
	InputText TableName( copiesText( hStmt ), szTableName, cbTableName );

	return runStatement( hStmt, SQL_API_SQLTABLEPRIVILEGES, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlTablePrivileges( CatalogName, CatalogName.getLength(),
															SchemaName, SchemaName.getLength(),
															TableName, TableName.getLength() );
	} );
}

///// SQLColumnPrivileges /////

SQLRETURN SQL_API SQLColumnPrivileges( SQLHSTMT hStmt,
										SQLCHAR *szCatalogName, SQLSMALLINT cbCatalogName,
										SQLCHAR *szSchemaName, SQLSMALLINT cbSchemaName,
										SQLCHAR *szTableName, SQLSMALLINT cbTableName,
										SQLCHAR *szColumnName, SQLSMALLINT cbColumnName )
{
	TRACE ("SQLColumnPrivileges");

	InputText CatalogName( copiesText( hStmt ), szCatalogName, cbCatalogName );
	InputText SchemaName( copiesText( hStmt ), szSchemaName, cbSchemaName );
	InputText TableName( copiesText( hStmt ), szTableName, cbTableName );
	InputText ColumnName( copiesText( hStmt ), szColumnName, cbColumnName );

	return runStatement( hStmt, SQL_API_SQLCOLUMNPRIVILEGES, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlColumnPrivileges( CatalogName, CatalogName.getLength(),
																SchemaName, SchemaName.getLength(),
																TableName, TableName.getLength(),
																ColumnName, ColumnName.getLength() );
	} );
}

///// SQLDrivers /////

SQLRETURN SQL_API SQLDrivers( SQLHENV hEnv, SQLUSMALLINT fDirection,
							SQLCHAR *szDriverDesc, SQLSMALLINT cbDriverDescMax,
							SQLSMALLINT *pcbDriverDesc,
							SQLCHAR *szDriverAttributes, SQLSMALLINT cbDrvrAttrMax,
							SQLSMALLINT *pcbDrvrAttr )
{
	TRACE ("SQLDrivers");
	GUARD_ENV( hEnv );

	return reportErrors( hEnv, [&]
	{
		return ((OdbcEnv*) hEnv)->sqlDrivers( fDirection, szDriverDesc, cbDriverDescMax,
											pcbDriverDesc, szDriverAttributes, cbDrvrAttrMax,
											pcbDrvrAttr );
	} );
}

///// SQLBindParameter /////

SQLRETURN SQL_API SQLBindParameter( SQLHSTMT hStmt, SQLUSMALLINT iPar, SQLSMALLINT fParamType,
									SQLSMALLINT fCType, SQLSMALLINT fSqlType, SQLULEN cbColDef,
									SQLSMALLINT ibScale, SQLPOINTER rgbValue, SQLLEN cbValueMax,
									SQLLEN *pcbValue )
{
	TRACE ("SQLBindParameter");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlBindParameter( iPar, fParamType, fCType, fSqlType,
														cbColDef, ibScale, rgbValue, cbValueMax,
														pcbValue );
	} );
}

///// SQLAllocHandle - global /////

SQLRETURN SQL_API SQLAllocHandle( SQLSMALLINT fHandleType, SQLHANDLE hInput, SQLHANDLE *phOutput )
{
	TRACE ("SQLAllocHandle");

	switch( fHandleType )
	{
	case SQL_HANDLE_ENV:
		{
			GUARD;
			return __SQLAllocHandle( fHandleType, hInput, phOutput );
		}

	case SQL_HANDLE_DBC:
		{
			GUARD_ENV( hInput );
			return __SQLAllocHandle( fHandleType, hInput, phOutput );
		}

	case SQL_HANDLE_STMT:
		{
			GUARD_HDBC_ALWAYS( hInput );
			return __SQLAllocHandle( fHandleType, hInput, phOutput );
		}

	case SQL_HANDLE_DESC:
		{
			GUARD_HDBC_ALWAYS( hInput );
			return __SQLAllocHandle( fHandleType, hInput, phOutput );
		}
	}

	return SQL_INVALID_HANDLE;
}

///// SQLBindParam /////

SQLRETURN SQL_API SQLBindParam( SQLHSTMT hStmt, SQLUSMALLINT parameterNumber,
							 SQLSMALLINT valueType, SQLSMALLINT parameterType,
							 SQLULEN lengthPrecision, SQLSMALLINT parameterScale,
							 SQLPOINTER parameterValue, SQLLEN *strLen_or_Ind )
{
	TRACE ("SQLBindParam");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*)hStmt)->sqlBindParameter( parameterNumber, SQL_PARAM_INPUT,
										valueType, parameterType, lengthPrecision, parameterScale,
										parameterValue, SQL_SETPARAM_VALUE_MAX, strLen_or_Ind );
	} );
}

///// SQLCloseCursor /////

SQLRETURN SQL_API SQLCloseCursor  (SQLHSTMT arg0)
{
	TRACE ("SQLCloseCursor");
	GUARD_HSTMT(arg0);

	return reportErrors( arg0, [&]
	{
		return ((OdbcStatement*) arg0)->sqlCloseCursor();
	} );
}

///// SQLColAttribute ///// ODBC 3.0 ///// ISO 92

SQLRETURN SQL_API SQLColAttribute( SQLHSTMT hStmt, SQLUSMALLINT columnNumber,
									SQLUSMALLINT fieldIdentifier, SQLPOINTER characterAttribute,
									SQLSMALLINT bufferLength, SQLSMALLINT *stringLength,
#if defined(_WIN64) || !defined(_WIN32)
									SQLLEN *numericAttribute )
#else
									SQLPOINTER numericAttribute )
#endif
{
	TRACE ("SQLColAttribute");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*)hStmt)->sqlColAttribute( columnNumber, fieldIdentifier,
														characterAttribute, bufferLength,
														stringLength, numericAttribute );
	} );
}

///// SQLCopyDesc ///// ODBC 3.0 /////

SQLRETURN SQL_API SQLCopyDesc( SQLHDESC sourceDescHandle, SQLHDESC targetDescHandle )
{
	TRACE ("SQLCopyDesc");
	CHECK_HANDLE( sourceDescHandle );
	CHECK_HANDLE( targetDescHandle );

	// Both connections are locked, always in the same order
	OdbcConnection *first = ((OdbcDesc*)sourceDescHandle)->connection;
	OdbcConnection *second = ((OdbcDesc*)targetDescHandle)->connection;
	if ( std::less<OdbcConnection*>()( second, first ) )
		std::swap( first, second );
	SafeConnectThread firstGuard( first );
	SafeConnectThread secondGuard( second != first ? second : NULL );
	CHECK_OPEN( sourceDescHandle );
	CHECK_OPEN( targetDescHandle );

	return reportErrors( targetDescHandle, [&]
	{
		return ((OdbcDesc*)targetDescHandle)->sqlCopyDesc( (OdbcDesc*)sourceDescHandle );
	} );
}

///// SQLEndTran ///// ODBC 3.0 ///// ISO 92

SQLRETURN SQL_API SQLEndTran( SQLSMALLINT handleType, SQLHANDLE handle,
								SQLSMALLINT completionType )
{
	TRACE ("SQLEndTran");

	switch ( handleType )
	{
	case SQL_HANDLE_DBC:
		return endTransaction( handle, completionType );

	case SQL_HANDLE_ENV:
		{
			GUARD_ENV( handle );
			return reportErrors( handle, [&]
			{
				return ((OdbcEnv*) handle)->sqlEndTran( completionType );
			} );
		}
	}

	return SQL_INVALID_HANDLE;
}

///// SQLFetchScroll /////

SQLRETURN SQL_API SQLFetchScroll( SQLHSTMT hStmt,
								SQLSMALLINT fetchOrientation, SQLLEN fetchOffset )
{
	TRACE ("SQLFetchScroll");

	return runStatement( hStmt, SQL_API_SQLFETCHSCROLL, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlFetchScroll( fetchOrientation, fetchOffset );
	} );
}

///// SQLFreeHandle /////

SQLRETURN SQL_API SQLFreeHandle( SQLSMALLINT handleType, SQLHANDLE handle )
{
	TRACE ("SQLFreeHandle\n");
	CHECK_HANDLE( handle );

	switch ( handleType )
	{
	case SQL_HANDLE_ENV:
		{
			GUARD;
			delete (OdbcEnv*) handle;
		}
		break;

	case SQL_HANDLE_DBC:
		{
			REFUSE_BUSY( (OdbcConnection*) handle );
			OdbcConnection *connection = (OdbcConnection*) handle;
			OdbcEnv *env = connection->env;

			// Same scheme as SQLFreeConnect: hold the environment lock through
			// the delete (the destructor unlinks via env->connectionClosed),
			// releasing only the connection lock before destroying the object.
			{
				SafeEnvThread envGuard (env);
				connection->Lock();
				connection->UnLock();
				delete connection;
			}
		}
		break;

	case SQL_HANDLE_STMT:
		{
			GUARD_HSTMT( handle );
			delete (OdbcStatement*) handle;
		}
		break;

	case SQL_HANDLE_DESC:
		{
			GUARD_HDESC( handle );
			if ( ((OdbcDesc*) handle)->headType == odtApplication )
				delete (OdbcDesc*) handle;
		}
		break;

	default:
		return SQL_INVALID_HANDLE;
	}

	return SQL_SUCCESS;
}

///// SQLGetConnectAttr /////

SQLRETURN SQL_API SQLGetConnectAttr( SQLHDBC hDbc,
								   SQLINTEGER attribute, SQLPOINTER value,
								   SQLINTEGER bufferLength, SQLINTEGER *stringLength )
{
	TRACE ("SQLGetConnectAttr");
	GUARD_HDBC( hDbc );

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlGetConnectAttr( attribute, value,
															bufferLength, stringLength );
	} );
}

///// SQLGetDescField /////

SQLRETURN SQL_API SQLGetDescField( SQLHDESC hDesc,
					   SQLSMALLINT recNumber, SQLSMALLINT fieldIdentifier,
					   SQLPOINTER value, SQLINTEGER bufferLength, SQLINTEGER *stringLength )
{
	TRACE ("SQLGetDescField");
	GUARD_HDESC( hDesc );

	return reportErrors( hDesc, [&]
	{
		return ((OdbcDesc*) hDesc)->sqlGetDescField( recNumber, fieldIdentifier,
													value, bufferLength, stringLength );
	} );
}

///// SQLGetDescRec /////

SQLRETURN SQL_API SQLGetDescRec( SQLHDESC hDesc,
								SQLSMALLINT recNumber, SQLCHAR *name,
								SQLSMALLINT bufferLength, SQLSMALLINT *stringLength,
								SQLSMALLINT *type, SQLSMALLINT *subType, 
								SQLLEN     *length, SQLSMALLINT *precision, 
								SQLSMALLINT *scale, SQLSMALLINT *nullable )
{
	TRACE ("SQLGetDescRec");
	GUARD_HDESC( hDesc );

	return reportErrors( hDesc, [&]
	{
		return ((OdbcDesc*) hDesc)->sqlGetDescRec( recNumber, name,
												bufferLength, stringLength, type, subType, 
												length, precision, scale, nullable );
	} );
}

///// SQLGetDiagField /////

SQLRETURN SQL_API SQLGetDiagField( SQLSMALLINT handleType, SQLHANDLE handle,
								SQLSMALLINT recNumber, SQLSMALLINT diagIdentifier,
								SQLPOINTER diagInfo, SQLSMALLINT bufferLength,
								SQLSMALLINT *stringLength )
{
	TRACE ("SQLGetDiagField");

	return readDiagnostics( handleType, handle, [=]( OdbcObject *object )
	{
		return object->sqlGetDiagField( recNumber, diagIdentifier, diagInfo, bufferLength, stringLength );
	} );
}

///// SQLGetDiagRec /////

SQLRETURN SQL_API SQLGetDiagRec( SQLSMALLINT handleType, SQLHANDLE handle,
								SQLSMALLINT recNumber, SQLCHAR *sqlState,
								SQLINTEGER *nativeError, SQLCHAR *messageText,
								SQLSMALLINT bufferLength, SQLSMALLINT *textLength )
{
	TRACE ("SQLGetDiagRec");

	return readDiagnostics( handleType, handle, [=]( OdbcObject *object )
	{
		return object->sqlGetDiagRec( handleType, recNumber, sqlState, nativeError, messageText,
													bufferLength, textLength );
	} );
}

///// SQLGetEnvAttr /////

SQLRETURN SQL_API SQLGetEnvAttr( SQLHENV hEnv,
							   SQLINTEGER attribute, SQLPOINTER value,
							   SQLINTEGER bufferLength, SQLINTEGER *stringLength )
{
	TRACE ("SQLGetEnvAttr");
	GUARD_ENV( hEnv );

	return reportErrors( hEnv, [&]
	{
		return ((OdbcEnv*) hEnv)->sqlGetEnvAttr( attribute, value,
												bufferLength, stringLength );
	} );
}

///// SQLGetStmtAttr /////

SQLRETURN SQL_API SQLGetStmtAttr( SQLHSTMT hStmt,
								SQLINTEGER attribute, SQLPOINTER value,
								SQLINTEGER bufferLength, SQLINTEGER *stringLength )
{
	TRACE ("SQLGetStmtAttr");
	GUARD_HSTMT( hStmt );

	if ( bufferLength <= SQL_LEN_BINARY_ATTR_OFFSET )
		bufferLength = -bufferLength + SQL_LEN_BINARY_ATTR_OFFSET;

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlGetStmtAttr( attribute, value,
														bufferLength, stringLength );
	} );
}

///// SQLSetConnectAttr /////

SQLRETURN SQL_API SQLSetConnectAttr( SQLHDBC hDbc, SQLINTEGER attribute,
									SQLPOINTER value, SQLINTEGER stringLength )
{
	TRACE ("SQLSetConnectAttr");
	GUARD_HDBC( hDbc );

	if ( stringLength <= SQL_LEN_BINARY_ATTR_OFFSET )
		stringLength = -stringLength + SQL_LEN_BINARY_ATTR_OFFSET;

	return reportErrors( hDbc, [&]
	{
		return ((OdbcConnection*) hDbc)->sqlSetConnectAttr( attribute, value, stringLength );
	} );
}

///// SQLSetDescField /////

SQLRETURN SQL_API SQLSetDescField( SQLHDESC hDesc,
								   SQLSMALLINT recNumber, SQLSMALLINT fieldIdentifier,
								   SQLPOINTER value, SQLINTEGER bufferLength )
{
	TRACE ("SQLSetDescField");
	GUARD_HDESC( hDesc );

	return reportErrors( hDesc, [&]
	{
		return ((OdbcDesc*) hDesc)->sqlSetDescField( recNumber, fieldIdentifier,
													value, bufferLength );
	} );
}

///// SQLSetDescRec /////

SQLRETURN SQL_API SQLSetDescRec( SQLHDESC hDesc,
							   SQLSMALLINT recNumber, SQLSMALLINT type,
							   SQLSMALLINT subType, SQLLEN length,
							   SQLSMALLINT precision, SQLSMALLINT scale,
							   SQLPOINTER data, SQLLEN *stringLength,
							   SQLLEN *indicator )
{
	TRACE ("SQLSetDescRec");
	GUARD_HDESC( hDesc );

	return reportErrors( hDesc, [&]
	{
		return ((OdbcDesc*) hDesc)->sqlSetDescRec( recNumber, type, subType,
													length, precision, scale,
													data, stringLength, indicator );
	} );
}

///// SQLSetEnvAttr /////

SQLRETURN SQL_API SQLSetEnvAttr( SQLHENV hEnv,
							   SQLINTEGER attribute, SQLPOINTER value,
							   SQLINTEGER stringLength )
{
	TRACE ("SQLSetEnvAttr");
	GUARD_ENV( hEnv );

	return reportErrors( hEnv, [&]
	{
		return ((OdbcEnv*) hEnv)->sqlSetEnvAttr( attribute, value, stringLength );
	} );
}

///// SQLSetStmtAttr /////

SQLRETURN SQL_API SQLSetStmtAttr( SQLHSTMT hStmt, SQLINTEGER attribute,
								 SQLPOINTER value, SQLINTEGER stringLength )
{
	TRACE ("SQLSetStmtAttr");
	GUARD_HSTMT( hStmt );

	return reportErrors( hStmt, [&]
	{
		return ((OdbcStatement*) hStmt)->sqlSetStmtAttr( attribute, value, stringLength );
	} );
}


///// SQLBulkOperations /////

SQLRETURN SQL_API SQLBulkOperations( SQLHSTMT hStmt, SQLSMALLINT operation )
{
	TRACE ("SQLBulkOperations");

	return runStatement( hStmt, SQL_API_SQLBULKOPERATIONS, [=]() mutable
	{
		return ((OdbcStatement*) hStmt)->sqlBulkOperations( operation );
	} );
}
