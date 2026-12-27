// A call that a statement makes in a thread of its own (SQL_ATTR_ASYNC_ENABLE), or a
// connection (SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE)
//
// The function that starts it returns SQL_STILL_EXECUTING. The program calls the same
// function again until it returns something else. Until then the handle belongs to the
// thread, and every other function except SQLCancel and the diagnostics is refused.

#ifndef _ASYNCCALL_H_
#define _ASYNCCALL_H_

#include <string.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include "OdbcObject.h"
#include "OdbcError.h"

namespace OdbcJdbcLibrary {

// How the driver tells the driver manager that a call is done, so that nobody has to ask.
// SQL_ASYNC_NOTIFICATION_CALLBACK in sqlspi.h, which not all systems have.
typedef SQLRETURN (SQL_API *AsyncNotification)( SQLPOINTER context, int last );

// Whether the driver manager can handle SQL_STILL_EXECUTING from every function. unixODBC
// can't: it unloads the driver when SQLDriverConnect returns that, and loses track of a
// statement after SQLFetch. The tests call the driver directly and set the variable
// FIREBIRD_ODBC_ASYNC_TEST. Don't set it for programs.
bool managerSupportsAsync();

// Whether the thread works for another user, as services do for their clients. The thread of
// an asynchronous call would connect as the user of the program instead.
bool isImpersonating();

// What a program is told about a handle that it can't use at the moment. The thread writes
// to the errors of the statement itself.
class BusyHandle : public OdbcObject
{
	std::mutex	mutex;

public:
	~BusyHandle() { clearErrors(); }

	virtual OdbcConnection* getConnection() { return NULL; }
	virtual OdbcObjectType getType() { return odbcTypeStatement; }

	SQLRETURN refuse();
	void forget();

	// For the functions that return diagnostics
	template <typename F>
	SQLRETURN read( F function )
	{
		std::lock_guard<std::mutex> lock( mutex );
		return function( (OdbcObject*)this );
	}
};

class AsyncCall
{
	typedef std::function<SQLRETURN()> Work;

	std::mutex				mutex;			// guards the members up to result
	std::condition_variable	wakeUp;			// of the thread
	std::condition_variable	finished;
	std::thread				thread;			// stays for the next calls
	Work					work;
	AsyncNotification		notification;	// NULL: the program polls
	SQLPOINTER				notificationContext;
	bool					notificationOwed;	// one for a SQL_STILL_EXECUTING
	bool					stopped;
	bool					done;
	SQLRETURN				result;
	SQLUSMALLINT			function;		// SQL_API_...
	std::atomic<bool>		pending;		// from the start until the program has the result
	std::atomic<bool>		cancelled;

	void run();
	SQLRETURN wait();

public:
	bool					enabled;		// SQL_ATTR_ASYNC_ENABLE
	BusyHandle				busy;

	AsyncCall();
	~AsyncCall() { stop(); }
	AsyncCall( const AsyncCall& ) = delete;
	AsyncCall& operator=( const AsyncCall& ) = delete;

	bool isPending() const { return pending; }
	void setNotification( AsyncNotification function );
	void setNotificationContext( SQLPOINTER context );
	void cancel() { cancelled = true; }
	bool isCancelled() const { return cancelled; }

	SQLRETURN start( SQLUSMALLINT functionId, Work call );
	SQLRETURN poll( SQLUSMALLINT functionId );
	void stop();	// waits for a call that is still running
};

// Text of the program. An asynchronous call needs its own copy, because the program or
// the driver manager can release the text as soon as the function has returned.
class InputText
{
	SQLCHAR		*pointer;
	int			length;
	bool		copied;
	std::string	copy;

public:
	InputText( bool makeCopy, SQLCHAR *text, int textLength )
		: pointer( text ), length( textLength ), copied( makeCopy && text )
	{
		if ( copied )
			copy.assign( (const char*)text, textLength >= 0 ? (size_t)textLength : strlen( (const char*)text ) );
	}

	operator SQLCHAR*()		{ return copied ? (SQLCHAR*)copy.c_str() : pointer; }
	int getLength() const	{ return length; }
};

}; // end namespace OdbcJdbcLibrary

#endif
