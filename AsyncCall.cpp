// A call that a statement or a connection makes in a thread of its own

#ifdef _WINDOWS
#include <windows.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <system_error>
#include "AsyncCall.h"

namespace OdbcJdbcLibrary {

bool managerSupportsAsync()
{
#ifdef _WINDOWS
	return true;
#else
	return getenv( "FIREBIRD_ODBC_ASYNC_TEST" ) != NULL;
#endif
}

bool isImpersonating()
{
#ifdef _WINDOWS
	HANDLE token = NULL;
	if ( OpenThreadToken( GetCurrentThread(), TOKEN_QUERY, TRUE, &token ) )
	{
		CloseHandle( token );
		return true;
	}
	return GetLastError() != ERROR_NO_TOKEN;
#else
	return false;
#endif
}

SQLRETURN BusyHandle::refuse()
{
	std::lock_guard<std::mutex> lock( mutex );
	clearErrors();
	return sqlReturn( SQL_ERROR, "HY010", "Function sequence error: an asynchronous call is still executing" );
}

void BusyHandle::forget()
{
	std::lock_guard<std::mutex> lock( mutex );
	clearErrors();
}

AsyncCall::AsyncCall()
	: notification( NULL ), notificationContext( NULL ), notificationOwed( false ),
	  stopped( false ), done( false ), result( SQL_SUCCESS ), function( 0 ), pending( false ), cancelled( false ),
	  enabled( false )
{
}

void AsyncCall::setNotification( AsyncNotification function )
{
	std::lock_guard<std::mutex> lock( mutex );
	notification = function;
}

void AsyncCall::setNotificationContext( SQLPOINTER context )
{
	std::lock_guard<std::mutex> lock( mutex );
	notificationContext = context;
}

SQLRETURN AsyncCall::start( SQLUSMALLINT functionId, Work call )
{
	if ( !thread.joinable() )
	{
		try
		{
			thread = std::thread( &AsyncCall::run, this );
		}
		catch ( const std::system_error & )
		{
			// The system has no more threads. A driver may always do a call at once.
			cancelled = false;
			return call();
		}
	}

	busy.forget();
	{
		std::lock_guard<std::mutex> lock( mutex );
		function = functionId;
		work = std::move( call );
		done = false;
		cancelled = false;
		pending = true;
	}
	wakeUp.notify_one();
	return wait();
}

SQLRETURN AsyncCall::poll( SQLUSMALLINT functionId )
{
	bool other;
	{
		std::lock_guard<std::mutex> lock( mutex );
		other = functionId != function;
	}
	if ( other )
		return busy.refuse();
	busy.forget();
	return wait();
}

// Most calls are done very soon. Waiting for them a moment saves the program many polls,
// and a program that polls without a pause doesn't take a whole processor.
SQLRETURN AsyncCall::wait()
{
	std::unique_lock<std::mutex> lock( mutex );
	if ( !finished.wait_for( lock, std::chrono::milliseconds( 1 ), [this] { return done; } ) )
	{
		notificationOwed = notification != NULL;
		return SQL_STILL_EXECUTING;
	}
	pending = false;
	return result;
}

void AsyncCall::run()
{
	std::unique_lock<std::mutex> lock( mutex );
	for ( ;; )
	{
		wakeUp.wait( lock, [this] { return stopped || work; } );
		if ( !work )
			return;

		Work call = std::move( work );
		work = nullptr;
		lock.unlock();
		const SQLRETURN returned = call();
		call = nullptr;
		lock.lock();

		result = returned;
		done = true;
		finished.notify_all();

		if ( notificationOwed )
		{
			// The driver manager calls the function again after this, perhaps before this returns
			notificationOwed = false;
			const AsyncNotification notify = notification;
			const SQLPOINTER context = notificationContext;
			lock.unlock();
			notify( context, 1 );
			lock.lock();
		}
	}
}

void AsyncCall::stop()
{
	if ( !thread.joinable() )
		return;
	{
		std::lock_guard<std::mutex> lock( mutex );
		stopped = true;
	}
	wakeUp.notify_one();
	thread.join();
}

}; // end namespace OdbcJdbcLibrary
