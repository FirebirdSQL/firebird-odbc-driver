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

#if !defined(_MAIN_H_INCLUDED_)
#define _MAIN_H_INCLUDED_

void trace (const char *msg);

#ifdef _WINDOWS
#define OUTPUT_MONITOR_EXECUTING(msg)  OutputDebugString(msg"\n");
#else
#define OUTPUT_MONITOR_EXECUTING(msg)
#endif

#ifdef DEBUG
#define TRACE(msg)		trace (msg"\n")
#else
#ifdef __MONITOR_EXECUTING
#define TRACE(msg)		OUTPUT_MONITOR_EXECUTING(msg)
#else
#define TRACE(msg)		
#endif
#endif

#include "OdbcConnection.h"
#include "OdbcStatement.h"
#include "OdbcDesc.h"
#include "OdbcEnv.h"

// A driver manager checks handles itself, but a program can also call the driver directly
#define CHECK_HANDLE(arg)		if ( !(arg) ) return SQL_INVALID_HANDLE

// A handle with an asynchronous call that isn't finished
#define REFUSE_BUSY(arg)		if ( ((arg))->isBusy() ) return ((arg))->refuseBusy()

// A connection that commits or disconnects at the moment
#define REFUSE_CONNECTION_BUSY(arg)	if ( ((arg))->isConnectionBusy() ) return ((arg))->refuseBusy()

// LOCK_... only lock. GUARD_... return from the function if the handle is null or busy
// with an asynchronous call, and then lock.

// SQLDisconnect may have freed the handle while this thread waited for the lock
#define CHECK_OPEN(arg)			if ( ((OdbcObject*)arg)->closed ) return (SQLRETURN)SQL_INVALID_HANDLE

#if(DRIVER_LOCKED_LEVEL == DRIVER_LOCKED_LEVEL_ENV)

#define GUARD					SafeDllThread wt
#define LOCK_ENV(arg)			GUARD
#define LOCK_HSTMT(arg)			GUARD
#define LOCK_HDBC(arg)			GUARD
#define LOCK_HDESC(arg)			GUARD
#define LOCK_HTYPE(arg,arg1)	GUARD

#else

#define GUARD					SafeDllThread wt
#define LOCK_ENV(arg)			SafeEnvThread wt((OdbcEnv*)arg)
#define LOCK_HSTMT(arg)			SafeConnectThread wt(((OdbcStatement*)arg)->connection); CHECK_OPEN(arg)
#define LOCK_HDBC(arg)			SafeConnectThread wt((OdbcConnection*)arg)
#define LOCK_HDESC(arg)			SafeConnectThread wt(((OdbcDesc*)arg)->connection); CHECK_OPEN(arg)
#define LOCK_HTYPE(arg,arg1)	SafeConnectThread wt(												\
									arg1==SQL_HANDLE_DBC ? (OdbcConnection*)arg:					\
									arg1==SQL_HANDLE_STMT ? ((OdbcStatement*)arg)->connection:		\
									arg1==SQL_HANDLE_DESC ? ((OdbcDesc*)arg)->connection : NULL ); CHECK_OPEN(arg)

#endif

#define GUARD_ENV(arg)			CHECK_HANDLE(arg); LOCK_ENV(arg)
#define GUARD_HSTMT(arg)		CHECK_HANDLE(arg); REFUSE_BUSY((OdbcStatement*)arg);		\
								REFUSE_CONNECTION_BUSY((OdbcStatement*)arg); LOCK_HSTMT(arg)
#define GUARD_HDBC(arg)			CHECK_HANDLE(arg); REFUSE_BUSY((OdbcConnection*)arg); LOCK_HDBC(arg)
#define GUARD_HDESC(arg)		CHECK_HANDLE(arg); LOCK_HDESC(arg)

// Allowed also while a statement of the connection is executing asynchronously
#define GUARD_HDBC_ALWAYS(arg)	CHECK_HANDLE(arg);													\
								if ( ((OdbcConnection*)arg)->asyncCall.isPending() )				\
									return ((OdbcConnection*)arg)->refuseBusy();					\
								LOCK_HDBC(arg)

namespace OdbcJdbcLibrary {

// Does the work of a function. The program that calls the driver may be written in C, so no
// exception may leave the driver: what the work didn't handle becomes an error of the handle.
template <typename F>
SQLRETURN reportErrors( SQLHANDLE handle, F &&work )
{
	OdbcObject *object = (OdbcObject*)handle;
	try
	{
		try
		{
			return (SQLRETURN)work();
		}
		catch ( const std::bad_alloc & )
		{
			object->sqlReturn( SQL_ERROR, "HY001", "Memory allocation error" );
		}
		catch ( const SQLException &ex )
		{
			object->postError( "HY000", ex );
		}
		catch ( const std::exception &ex )
		{
			object->postError( "HY000", ex );
		}
	}
	catch ( const std::exception & )
	{
		// There isn't even memory for the message
	}
	return SQL_ERROR;
}

// Text must be copied for the call that starts, but not for one that only asks if it is done
inline bool copiesText( SQLHSTMT hStmt )
{
	OdbcStatement *statement = (OdbcStatement*)hStmt;
	return statement && statement->asyncCall.enabled && !statement->isBusy();
}

// Does the work of a function that can execute asynchronously
template <typename F>
SQLRETURN runStatement( SQLHSTMT hStmt, SQLUSMALLINT functionId, F work )
{
	CHECK_HANDLE( hStmt );
	OdbcStatement *statement = (OdbcStatement*)hStmt;
	CHECK_OPEN( hStmt );

	if ( statement->isBusy() )
		return statement->pollAsyncCall( functionId );

	REFUSE_CONNECTION_BUSY( statement );

	if ( statement->canExecuteAsync( functionId ) )
		return statement->startAsyncCall( functionId, [=]() mutable
		{
			LOCK_HSTMT( hStmt );
			OdbcStatement::ServerCall call( statement );
			if ( statement->asyncCall.isCancelled() )
				return statement->cancelledBeforeStart( functionId );
			return reportErrors( hStmt, work );
		} );

	LOCK_HSTMT( hStmt );
	return reportErrors( hStmt, work );
}

// The same for the text of a connection
inline bool copiesConnectText( SQLHDBC hDbc )
{
	OdbcConnection *connection = (OdbcConnection*)hDbc;
	return connection && connection->asyncCall.enabled && !connection->isBusy();
}

// Does the work of a function of a connection that can execute asynchronously. The work locks
// what it needs. canWait: false if this call must be done at once.
template <typename F>
SQLRETURN runConnection( SQLHDBC hDbc, SQLUSMALLINT functionId, bool canWait, F work )
{
	CHECK_HANDLE( hDbc );
	OdbcConnection *connection = (OdbcConnection*)hDbc;

	if ( connection->asyncCall.isPending() )
		return connection->asyncCall.poll( functionId );
	REFUSE_BUSY( connection );

	if ( !connection->asyncCall.enabled || !canWait )
		return reportErrors( hDbc, work );

	const bool connecting = functionId != SQL_API_SQLDISCONNECT && functionId != SQL_API_SQLENDTRAN;
	if ( connecting && isImpersonating() )
		return reportErrors( hDbc, work );

	return connection->asyncCall.start( functionId, [=]() mutable
	{
		if ( connection->asyncCall.isCancelled() )
			return connection->cancelledCall( functionId, false );
		const SQLRETURN ret = reportErrors( hDbc, work );
		if ( connecting && connection->asyncCall.isCancelled() && SQL_SUCCEEDED( ret ) )
			return connection->cancelledCall( functionId, true );
		return ret;
	} );
}

// Diagnostics of a handle. Those of a busy one belong to the thread that uses it.
template <typename F>
SQLRETURN readDiagnostics( SQLSMALLINT handleType, SQLHANDLE handle, F function )
{
	CHECK_HANDLE( handle );
	if ( handleType == SQL_HANDLE_STMT
		&& ( ((OdbcStatement*)handle)->isBusy() || ((OdbcStatement*)handle)->isConnectionBusy() ) )
		return ((OdbcStatement*)handle)->asyncCall.busy.read( function );
	if ( handleType == SQL_HANDLE_DBC && ((OdbcConnection*)handle)->isBusy() )
		return ((OdbcConnection*)handle)->asyncCall.busy.read( function );

	LOCK_HTYPE( handle, handleType );
	return function( (OdbcObject*)handle );
}

}; // end namespace OdbcJdbcLibrary

#endif // !defined(_MAIN_H_INCLUDED_)
