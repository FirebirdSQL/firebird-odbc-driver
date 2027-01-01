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
 *  The Original Code was created by James A. Starkey
 *
 *  Copyright (c) 1999, 2000, 2001 James A. Starkey
 *  All Rights Reserved.
 *
 *
 *	Changes
 *	2003-03-24	OdbcStatement.cpp
 *				Contributed by Norbert Meyer
 *				o In sqlExtendedFetch() add support for
 *				  applications which only check rowCountPointer
 *				o In setValue()
 *				  Empty strings have len = 0, so test for that
 *				o In setParameter() and executeStatement()
 *				  test for binding->indicatorPointer
 *
 *	2003-03-24	OdbcStatement.cpp
 *				Contributed by Carlos Guzman Alvarez
 *				Remove updatePreparedResultSet from OdbStatement 
 *				and achieve the same goal in another way.
 *
 *	2003-03-24	OdbcStatement.cpp
 *				Contributed by Roger Gammans
 *				Fix a segv in SQLBindCol()
 *
 *	2002-11-21	OdbcStatement.cpp
 *				Contributed by C. G. Alvarez
 *				Improved handling of TIME datatype
 *
 *	2002-11-21	OdbcStatement.cpp
 *				Contributed by C. G. Alvarez
 *				Modification to OdbcStatement::sqlExtendedFetch
 *				to support SQL_API_SQLEXTENDEDFETCH
 *
 *  2002-10-11	OdbcStatement.cpp
 *				Contributed by C. G. Alvarez
 *				Extensive modifications to blob reading and writing
 *
 *  2002-10-11	OdbcStatement.cpp
 *				Contributed by C. G. Alvarez
 *				Added sqlNumParams()
 *
 *  2002-08-14	OdbcStatement.cpp
 *				Contributed by C. G. Alvarez
 *				Minor enhancements to sqlGetSmtAttr and sqlSetStmtAttr.
 *
 *
 *	2002-08-12	OdbcStatement.cpp
 *				Added changes from C. G. Alvarez to so that
 *				sqlColAttributes() called with SQL_COLUMN_TYPE_NAME returns 
 *				the name of the type instead of the number of the type.
 *				Similarly, sqlColAttribute() will return string for 
 *				SQL_DESC_TYPE_NAME.
 *				
 *				Added sqlTablePrivileges()
 *
 *
 *	2002-07-08	OdbcStatement.cpp
 *				Added changes from C. G. Alvarez to return
 *				SQL_DESC_UNNAMED and SQL_DESC_BASE_TABLE_NAME
 *				from sqlColAtrributes()
 *
 *	2002-06-26	OdbcStatement.cpp
 *				Added changes from C. G. Alvarez to provide 
 *				better support for remote views.
 *
 *	2002-06-26	OdbcStatement::OdbcStatement
 *				Initialised numberColumns in constructor (Roger Gammans)
 *
 *	2002-06-17	OdbcStatement::setParameter()
 *				Submitted by C. G. Alvarez
 *				Added code to handle returning strings that are not
 *				null terminated.
 *
 *	2002-06-08	OdbcStatement.cpp
 *				Submitted by B. Schulte
 *				sqlNumResultCols().
 *				This fixes the bug : ' I can't edit my remote-views 
 *				in Visual FoxPro'. If the resultSet does not exist, 
 *				execute it, to get a valid resultSet. Foxpro calls 
 *				this function to get all column-descriptions for 
 *				its remote-views. 
 *
 *	2002-06-04	OdbcdStatement.cpp
 *				submitted by Robert Milharcic
 *				Extensive changes to improve writing and 
 *				retrieval of binary blobs
 *
 *	2002-05-20	Updated OdbcStatement.cpp 
 *
 *				Contributed by Pier Alberto GUIDOTTI
 *				o Use RM's changes to support reading 
 *				  text blobs too.
 *
 *	2002-05-20	Updated OdbcStatement.cpp 
 *
 *				Contributed by Robert Milharcic
 *				o Several changes to allow reading of binary blobs
 *				  See code commented with //Added by RM or //From RM
 *
 *
 *	2002-05-20	Updated OdbcStatement.cpp 
 *
 *				Contributed by Bernhard Schulte 
 *				o Use TimeStamp instead of DateTime in setParameter().
 *
 *
 */

// OdbcStatement.cpp: implementation of the OdbcStatement class.
//
//////////////////////////////////////////////////////////////////////
#ifndef _WINDOWS
#include <wchar.h>
#endif
#include <memory.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include <limits>
#include "IscDbc/Connection.h"
#include "IscDbc/SQLException.h"
#include "OdbcEnv.h"
#include "OdbcConnection.h"
#include "OdbcStatement.h"
#include "OdbcError.h"
#include "DescRecord.h"
#include "FirebirdTypes.h"

#ifndef SQL_ATTR_ASYNC_STMT_NOTIFICATION_CALLBACK	// sqlspi.h
#define SQL_ATTR_ASYNC_STMT_NOTIFICATION_CALLBACK	30
#define SQL_ATTR_ASYNC_STMT_NOTIFICATION_CONTEXT	31
#endif

#ifdef DEBUG                               
#define TRACE(msg)		OutputDebugString(#msg"\n");
#define TRACE02(msg,val)  TraceOutput(#msg,val)
#else
#define TRACE(msg)		
#define TRACE02(msg,val)
#endif

namespace OdbcJdbcLibrary {

using namespace IscDbcLibrary;

static void TraceOutput(char * msg, intptr_t val)
{
	char buf[80];
	sprintf( buf, "\t%s = %" PRIu64 " : %p\n", msg, val, (void*)val );
	OutputDebugString(buf);
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

OdbcStatement::OdbcStatement(OdbcConnection *connect, int statementNumber)
{
	connection = connect;
	resultSet = NULL;
	statement = connection->connection->createInternalStatement();
	bulkInsert = NULL;
	asyncCall.enabled = connect->asyncEnabled;
	execute = &OdbcStatement::executeStatement;
	updateCountParamArray = -1;
	keysetSize = 0;
	extendedRowsetSize = 1;
	fetchNext = &ResultSet::nextFetch;
	schemaFetchData = true;
	metaData = NULL;
	cancel = false;
	countFetched = 0l;
	enFetch = NoneFetch;
    parameterNeedData = 0;	
	waitingForData = false;
	maxRows = 0;
	forwardRowsFetched = 0;
	forwardRow = 0;
	closeCursorAtEnd = false;
	maxLength = 0;
	callDepth = 0;
	callNumber = 0;
	callTimedOut = false;
	queryTimeout = 0;
	callLimitOfConnection = false;
	callHasDeadline = false;
	watchdogIdle = false;
	watchdogStop = false;
	applicationRowDescriptor = connection->allocDescriptor (odtApplicationRow);
	saveApplicationRowDescriptor = applicationRowDescriptor;
	applicationParamDescriptor = connection->allocDescriptor (odtApplicationParameter);
	saveApplicationParamDescriptor = applicationParamDescriptor;
	implementationRowDescriptor = connection->allocDescriptor (odtImplementationRow);
	implementationParamDescriptor = connection->allocDescriptor (odtImplementationParameter);
	implementationGetDataDescriptor = NULL;
	fetchRetData = SQL_RD_ON;
	sqldataOutOffsetPtr = NULL;
	numberColumns = 0;
	rowNumberParamArray = 0;
	needDataParamArray = false;
	registrationOutParameter = false;
	isRegistrationOutParameter = false;
	currentStream = -1;
	outputStreamed = false;
	outputMarkers = 0;
	isCallOfSelectable = false;
	isResultSetFromSystemCatalog = false;
	isFetchStaticCursor = false;
	currency = SQL_CONCUR_READ_ONLY;
	cursorType = SQL_CURSOR_FORWARD_ONLY;
	cursorName.Format ("SQL_CUR%d", statementNumber);
	setPreCursorName = false;
	cursorScrollable = SQL_NONSCROLLABLE;
	enableAutoIPD = SQL_TRUE;
	useBookmarks = SQL_UB_OFF;
	cursorSensitivity = SQL_INSENSITIVE;
	fetchBookmarkPtr = NULL;
	noscanSQL = SQL_NOSCAN_OFF;
	bindOffsetColumnWiseBinding = 0;
	bindOffsetIndColumnWiseBinding = 0;

	listBindIn = new ListBindColumn;
	convert = new OdbcConvert(this);
	listBindOut = new ListBindColumn;
	listBindGetData = NULL;
}

OdbcStatement::~OdbcStatement()
{
	if ( closed )
		return;		// close() has freed everything else

	OdbcDesc *own[] = { saveApplicationRowDescriptor, saveApplicationParamDescriptor,
						implementationRowDescriptor, implementationParamDescriptor };
	close();
	connection->statementDeleted (this);
	for ( OdbcDesc *descriptor : own )
		delete descriptor;
}

// Frees everything but the descriptors of the statement, which the connection also keeps
void OdbcStatement::close()
{
	if ( isBusy() )
	{
		sqlCancel();
		--connection->asyncCalls;
	}
	asyncCall.stop();
	stopWatchdog();
	// Descriptors of the program stay as they are
	applicationRowDescriptor = saveApplicationRowDescriptor;
	applicationParamDescriptor = saveApplicationParamDescriptor;
	try
	{
		releaseBindings();
		releaseParameters();
		releaseStatement();
	}
	catch ( ... ) { }
	statement->release();
	statement = NULL;
	delete convert;
	convert = NULL;
	delete listBindIn;
	listBindIn = NULL;
	delete listBindOut;
	listBindOut = NULL;
	delete listBindGetData;
	listBindGetData = NULL;
	delete implementationGetDataDescriptor;
	implementationGetDataDescriptor = NULL;
	delete bulkInsert;
	bulkInsert = NULL;

	// SQLCancel does not take the lock of the connection
	std::lock_guard<std::mutex> lock( callMutex );
	closed = true;
}

void OdbcStatement::beginServerCall()
{
	std::lock_guard<std::mutex> lock( callMutex );

	if ( callDepth++ )
		return;

	++callNumber;
	callTimedOut = false;

	// The shorter of the two limits, where 0 is no limit
	SQLULEN limit = queryTimeout;
	const SQLULEN limitOfConnection = connection->requestTimeout;
	callLimitOfConnection = limitOfConnection && ( !limit || limitOfConnection < limit );
	if ( callLimitOfConnection )
		limit = limitOfConnection;
	callHasDeadline = limit > 0;

	if ( !callHasDeadline )
		return;

	callDeadline = Clock::now() + std::chrono::seconds( limit );

	// The thread stays for the next calls. It is woken up only if it would come
	// too late by itself, so that a loop of fetches costs no thread switches.
	if ( !watchdog.joinable() )
	{
		watchdogWakesAt = callDeadline;
		watchdog = std::thread( &OdbcStatement::watchQueryTimeout, this );
	}
	else if ( watchdogIdle || watchdogWakesAt > callDeadline )
		watchdogWakeUp.notify_one();
}

void OdbcStatement::endServerCall()
{
	{
		std::lock_guard<std::mutex> lock( callMutex );

		if ( --callDepth )
			return;
		callHasDeadline = false;
	}

	connection->connection->absorbCancel();
}

// Stops the current call. A step that must not be interrupted, such as ending a
// transaction, is waited for, but not for long. callMutex is locked.
bool OdbcStatement::interruptCall( std::unique_lock<std::mutex>& lock )
{
	unsigned number = callNumber;

	for ( int n = 0; n < 1000 && callDepth && callNumber == number; ++n )
	{
		if ( connection->connection->cancelOperation() )
			return true;

		lock.unlock();
		std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
		lock.lock();
	}

	return false;
}

void OdbcStatement::watchQueryTimeout()
{
	std::unique_lock<std::mutex> lock( callMutex );

	while ( !watchdogStop )
	{
		if ( !callHasDeadline )
		{
			watchdogIdle = true;
			watchdogWakeUp.wait( lock );
			watchdogIdle = false;
		}
		else if ( Clock::now() < callDeadline )
		{
			watchdogWakesAt = callDeadline;
			watchdogWakeUp.wait_until( lock, watchdogWakesAt );
		}
		else
		{
			callTimedOut = true;
			callHasDeadline = false;
			interruptCall( lock );
		}
	}
}

void OdbcStatement::stopWatchdog()
{
	if ( !watchdog.joinable() )
		return;

	{
		std::lock_guard<std::mutex> lock( callMutex );
		watchdogStop = true;
	}
	watchdogWakeUp.notify_one();
	watchdog.join();
}

// The server reports a timeout as a cancelled operation
OdbcError* OdbcStatement::postError( const char *sqlState, const SQLException &exception )
{
	const int cancelled = 335544794;	// isc_cancelled, HY008

	if ( exception.getFbcode() == cancelled )
	{
		std::lock_guard<std::mutex> lock( callMutex );
		if ( callTimedOut && callLimitOfConnection )
			return OdbcObject::postError( "HYT01", JString( "Connection timeout expired" ) );
		if ( callTimedOut )
			return OdbcObject::postError( "HYT00", JString( "Query timeout expired" ) );
	}

	return OdbcObject::postError( sqlState, exception );
}

OdbcConnection* OdbcStatement::getConnection()
{
	return connection;
}

OdbcObjectType OdbcStatement::getType()
{
	return odbcTypeStatement;
}

inline StatementMetaData* OdbcStatement::getStatementMetaDataIRD()
{ 
	return resultSet ? resultSet->getMetaData() : statement->getStatementMetaDataIRD(); 
}

inline void OdbcStatement::clearErrors()
{
	sqlDiagRowCount = 0;	// also without messages: a call that affects no rows
	if ( infoPosted )
		OdbcObject::clearErrors();
}

SQLRETURN OdbcStatement::sqlTables(SQLCHAR * catalog, int catLength, 
								 SQLCHAR * schema, int schemaLength, 
								 SQLCHAR * table, int tableLength, 
								 SQLCHAR * type, int typeLength)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	std::deque<std::string> temp;

	const char *cat = getString (temp, catalog, catLength, NULL);
	const char *scheme = getString (temp, schema, schemaLength, NULL);
	const char *tbl = getString (temp, table, tableLength, NULL);
	const char *typeString = getString (temp, type, typeLength, "");

	const char *typeVector [16];
	int numberTypes = 0;

	for (const char *q = typeString; *q && numberTypes < 16;)
		if (*q == ' ')
			++q;
		else
		{
			std::string name;
			if (*q == '\'')
			{
				for (++q; *q && *q++ != '\'';)
					name += q [-1];
				while (*q && *q++ != ',')
					;
			}
			else
				for (char c; *q && (c = *q++) != ',';)
					name += c;
			temp.push_back( name );
			typeVector [numberTypes++] = temp.back().c_str();
		}

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->getTables (cat, scheme, tbl, numberTypes, typeVector));
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlTablePrivileges(SQLCHAR * catalog, int catLength, 
								 SQLCHAR * schema, int schemaLength, 
								 SQLCHAR * table, int tableLength)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	std::deque<std::string> temp;

	const char *cat			= getString (temp, catalog, catLength, NULL);
	const char *scheme		= getString (temp, schema, schemaLength, NULL);
	const char *tbl			= getString (temp, table, tableLength, NULL);

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->getTablePrivileges (cat, scheme, tbl));
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlColumnPrivileges(SQLCHAR * catalog, int catLength, 
								 SQLCHAR * schema, int schemaLength, 
								 SQLCHAR * table, int tableLength,
								 SQLCHAR * column, int columnLength)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	std::deque<std::string> temp;

	const char *cat		= getString (temp, catalog, catLength, NULL);
	const char *scheme	= getString (temp, schema, schemaLength, NULL);
	const char *tbl		= getString (temp, table, tableLength, NULL);
	const char *col		= getString (temp, column, columnLength, NULL);

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->getColumnPrivileges (cat, scheme, tbl, col));
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

// The number of ? in the text, without those in quotes and comments
static int countMarkers( const char * text )
{
	int count = 0;

	while ( *text )
	{
		const char *end = NULL;

		if ( *text == '\'' || *text == '"' )
			end = strchr( text + 1, *text );
		else if ( text[0] == '-' && text[1] == '-' )
			end = strchr( text, '\n' );
		else if ( text[0] == '/' && text[1] == '*' )
		{
			if ( (end = strstr( text + 2, "*/" )) != NULL )
				++end;
		}
		else
		{
			count += *text++ == '?';
			continue;
		}

		if ( !end )
			break;

		text = end + 1;
	}

	return count;
}

static const char * skipSpaces( const char * text )
{
	while ( *text && isspace( (unsigned char)*text ) )
		++text;
	return text;
}

// {? = call P(...)}
static bool hasReturnValue( const char * text )
{
	text = skipSpaces( text );
	if ( *text != '{' )
		return false;
	text = skipSpaces( text + 1 );
	return *text == '?' && *skipSpaces( text + 1 ) == '=';
}

// ODBC 3.8, missing in older headers of unixODBC
#ifndef SQL_PARAM_INPUT_OUTPUT_STREAM
#define SQL_PARAM_INPUT_OUTPUT_STREAM	8
#define SQL_PARAM_OUTPUT_STREAM			16
#endif
#ifndef SQL_PARAM_DATA_AVAILABLE
#define SQL_PARAM_DATA_AVAILABLE		101
#endif
#ifndef SQL_APD_TYPE
#define SQL_APD_TYPE					(-100)
#endif

static bool isStreamedParamType( int parameterType )
{
	return parameterType == SQL_PARAM_OUTPUT_STREAM || parameterType == SQL_PARAM_INPUT_OUTPUT_STREAM;
}

static bool isOutputType( int parameterType )
{
	return parameterType == SQL_PARAM_OUTPUT || parameterType == SQL_PARAM_OUTPUT_STREAM;
}

// ODBC has the return value of {? = call P(...)} as parameter 1, followed by the inputs.
// Programs can also bind only the inputs, or the output after them, as in other calls.
bool OdbcStatement::isReturnValueBound()
{
	return !returnValueCall.empty() && applicationParamDescriptor->headCount > 0
		&& applicationParamDescriptor->getDescRecord( 1 )->isDefined
		&& isOutputType( implementationParamDescriptor->getDescRecord( 1 )->parameterType );
}

// The program reads the value of such a parameter with SQLGetData. What it has bound as its
// address is only a token, never a buffer.
bool OdbcStatement::isStreamedParam( int param )
{
	return isStreamedParamType( implementationParamDescriptor->getDescRecord( param )->parameterType );
}

bool OdbcStatement::hasStreamedParam()
{
	for ( int param = 1; param <= applicationParamDescriptor->headCount; ++param )
		if ( applicationParamDescriptor->getDescRecord( param )->isDefined && isStreamedParam( param ) )
			return true;
	return false;
}

// The procedure has returned its values. The transaction stays open until they are read.
void OdbcStatement::beginOutputStream()
{
	const int inputs = implementationParamDescriptor->metaDataIn->getColumnCount();

	for ( CBindColumn * bindParam = listBindOut->GetHeadPosition(); bindParam; bindParam = listBindOut->GetNext() )
		if ( isStreamedParamType( bindParam->impRecord->parameterType ) )
		{
			const bool isReturnValue = implementationParamDescriptor->isReturnValueFirst && bindParam->column == 1;
			streamedParams.push_back( { isReturnValue ? 1 : inputs + bindParam->column, bindParam->column } );
		}

	currentStream = -1;
	outputStreamed = !streamedParams.empty();
}

// All values are read, or the program doesn't want the rest
void OdbcStatement::endOutputStream()
{
	if ( !outputStreamed )
		return;

	streamedParams.clear();
	currentStream = -1;
	outputStreamed = false;
	statement->commitAutoProcedure();
}

// The parameters can be bound in the other order after the statement was prepared
SQLRETURN OdbcStatement::updateReturnValue()
{
	const bool isFirst = isReturnValueBound();

	if ( !statement->isActive() || isFirst == implementationParamDescriptor->isReturnValueFirst )
		return SQL_SUCCESS;

	if ( isCallOfSelectable )
	{
		// Without the return value it is a query, see sqlPrepare()
		std::string sql = returnValueCall;
		const bool prepared = preparedByProgram;
		const SQLRETURN ret = sqlPrepare( (SQLCHAR*)sql.c_str(), SQL_NTS );
		preparedByProgram = prepared;
		return ret;
	}

	implementationParamDescriptor->isReturnValueFirst = isFirst;
	resetBindings();
	return SQL_SUCCESS;
}

// The records of a descriptor have been replaced: the lists of the bindings point to the old ones
void OdbcStatement::descriptorChanged(OdbcDesc * descriptor)
{
	if ( descriptor != applicationRowDescriptor && descriptor != applicationParamDescriptor )
		return;

	listBindIn->removeAll();
	listBindOut->removeAll();
	applicationRowDescriptor->clearPrepared();
	applicationParamDescriptor->clearPrepared();
	rebindColumn();		// parameters are bound at the next execution
}

// The program frees a descriptor of its own: the automatic one is used again
void OdbcStatement::descriptorFreed(OdbcDesc * descriptor)
{
	if ( descriptor != applicationRowDescriptor && descriptor != applicationParamDescriptor )
		return;

	if ( isWaitingForDataOf( descriptor ) )
		parameterNeedData = 0, needDataParamArray = false, waitingForData = false;
	if ( descriptor == applicationRowDescriptor )
		applicationRowDescriptor = saveApplicationRowDescriptor;
	if ( descriptor == applicationParamDescriptor )
		applicationParamDescriptor = saveApplicationParamDescriptor;

	descriptorChanged( applicationRowDescriptor );
}

bool OdbcStatement::isWaitingForDataOf(OdbcDesc * descriptor)
{
	return waitingForData && descriptor == applicationParamDescriptor;
}

SQLRETURN OdbcStatement::useDescriptor(OdbcDesc *& current, OdbcDesc * automatic, OdbcDesc * descriptor)
{
	if ( !descriptor )
		descriptor = automatic;
	if ( descriptor == current )
		return sqlSuccess();

	if ( isWaitingForDataOf( current ) )
		return sqlReturn (SQL_ERROR, "HY010", "Function sequence error");
	if ( descriptor != automatic && descriptor->headAllocType == SQL_DESC_ALLOC_AUTO )
		return sqlReturn (SQL_ERROR, "HY017", "Invalid use of an automatically allocated descriptor handle");
	if ( descriptor->connection != connection )
		return sqlReturn (SQL_ERROR, "HY024", "The descriptor belongs to another connection");

	current = descriptor;
	descriptorChanged( current );
	return infoPosted ? SQL_SUCCESS_WITH_INFO : sqlSuccess();
}

void OdbcStatement::resetBindings()
{
	registrationOutParameter = false;
	listBindIn->removeAll();
	listBindOut->removeAll();
	applicationRowDescriptor->clearPrepared();
	rebindColumn();
	implementationParamDescriptor->clearPrepared();
	implementationParamDescriptor->updateDefinedIn();
	applicationParamDescriptor->clearPrepared();
}

SQLRETURN OdbcStatement::sqlPrepare(SQLCHAR * sql, int sqlLength)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	int retNativeSQL = 0;
	outputMarkers = 0;
	returnValueCall.clear();
	isCallOfSelectable = false;
	implementationParamDescriptor->isReturnValueFirst = false;
	JString temp, tempNative;
	std::string procedureText;
	const char *string = (const char*) sql;

	if (sqlLength != SQL_NTS)
	{
		temp = JString ((const char*) sql, sqlLength);
		string = temp;
	}

#ifdef DEBUG
	{
		char tempDebugStr [8196];
		sprintf (tempDebugStr, "Preparing statement:\n\t%.8170s\n", string);
		OutputDebugString (tempDebugStr);
	}
#endif

	try
	{
		if ( noscanSQL == SQL_NOSCAN_OFF )
		{
			int lenstrSQL = (int)strlen(string);
			int lennewstrSQL = nativeSqlBufferSize( string, lenstrSQL );
			
			retNativeSQL = connection->connection->getNativeSql( string, lenstrSQL, tempNative. getBuffer( lennewstrSQL ), lennewstrSQL, &lenstrSQL );

			if ( retNativeSQL > 0 )
			{
				retNativeSQL = 0;
				// Markers for output values are not in the text for the server:
				// {call P(?, ?, ?)} becomes "execute procedure P(?, ?)"
				outputMarkers = countMarkers( string );
				if ( hasReturnValue( string ) )
					returnValueCall = string;
				string = tempNative;
				outputMarkers = MAX( 0, outputMarkers - countMarkers( string ) );

				if ( !returnValueCall.empty() )
				{
					// getNativeSql() has made a query of the call if the procedure has SUSPEND.
					// The return value is that of the first row, as with EXECUTE PROCEDURE.
					static const char query[] = "select * from ";
					const char *start = skipSpaces( string );
					isCallOfSelectable = !strncmp( start, query, sizeof( query ) - 1 );

					if ( isCallOfSelectable && isReturnValueBound() )
					{
						procedureText = std::string( "execute procedure " ) + ( start + sizeof( query ) - 1 );
						string = procedureText.c_str();
					}
				}
			}
		}

#ifdef DEBUG
		{
			char tempDebugStr [8196];
			sprintf (tempDebugStr, "Preparing statement:\n\t%.8170s\n", string);
			OutputDebugString (tempDebugStr);
		}
#endif

		sqlPrepareString = string;

		implementationParamDescriptor->releasePrepared();

		if ( !retNativeSQL )
		{
			statement->prepareStatement (string);
		
			if ( statement->isActiveSelect() )
				execute = &OdbcStatement::executeStatement;
			else if ( statement->isActiveProcedure() )
				execute = &OdbcStatement::executeProcedure;
			else if ( statement->isActiveModify() && applicationParamDescriptor->headArraySize > 1 )
				execute = &OdbcStatement::executeStatementParamArray;
			else
				execute = &OdbcStatement::executeStatement;

			registrationOutParameter = false;
			listBindIn->removeAll();
			listBindOut->removeAll();
			implementationRowDescriptor->setDefaultImplDesc (statement->getStatementMetaDataIRD());
			implementationParamDescriptor->setDefaultImplDesc (statement->getStatementMetaDataIRD(), statement->getStatementMetaDataIPD());
			applicationRowDescriptor->clearPrepared();
			rebindColumn();
			numberColumns = statement->getStatementMetaDataIRD()->getColumnCount();
			implementationParamDescriptor->isReturnValueFirst = isReturnValueBound();
			implementationParamDescriptor->updateDefinedIn();
			applicationParamDescriptor->clearPrepared();
			
			if ( enableAutoIPD == SQL_TRUE )
				rebindParam();
		}
		else 
		{
			switch ( retNativeSQL )
			{
			case -1: // replace commit
				execute = &OdbcStatement::executeCommit;
				break;

			case -2: // replace rollback
				execute = &OdbcStatement::executeRollback;
				break;

			case -3: // create database
				execute = &OdbcStatement::executeCreateDatabase;
				break;

			case -4: // use local statement param Transaction
				statement->setActiveLocalParamTransaction();
				execute = &OdbcStatement::executeNone;
				break;

			case -7: // declare local statement param Transaction
				statement->declareLocalParamTransaction();
				execute = &OdbcStatement::executeNone;
				break;

			case -5: // use connect param Transaction
			case -6: // use all connections param Transaction
				statement->delActiveLocalParamTransaction();
				execute = &OdbcStatement::executeNone;
				break;
			}
		}
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	preparedByProgram = true;
	return sqlSuccess();
}

void OdbcStatement::releaseStatement()
{
	preparedByProgram = false;
	eof = false;
	cancel = false;
	numberColumns = 0;
	releaseResultSet();
	statement->drop();
}

void OdbcStatement::releaseResultSet()
{
	try
	{
		endOutputStream();
	}
	catch ( const std::exception& )
	{
		// Only without a driver manager: it doesn't let a program execute or prepare again
		// before the values are read or given up, and those calls report the error
	}

	if (resultSet)
	{
		resultSet->release();
		resultSet = NULL;
		metaData  = NULL;
		sqldataOutOffsetPtr = NULL;
		implementationRowDescriptor->clearDefined();
		implementationParamDescriptor->clearDefined();
	}
	
	lastRowsetSize = 0;
	rowsInRowset = 0;
	rowInRowset = 0;
	forwardRow = 0;
	std::vector<char>().swap( keptRows );
	closeCursorAtEnd = false;
	countFetched = 0;
	isResultSetFromSystemCatalog = false;

	if ( implementationGetDataDescriptor )
	{
		delete implementationGetDataDescriptor;
		implementationGetDataDescriptor = NULL;
		delete listBindGetData;
		listBindGetData = NULL;
	}

	if ( bulkInsert )
	{
		delete bulkInsert;
		bulkInsert = NULL;
	}
}

void OdbcStatement::setResultSet(ResultSet * results, bool fromSystemCatalog)
{
	execute = &OdbcStatement::executeStatement;
	fetchNext = &ResultSet::nextFetch;
	resultSet = results;
	isResultSetFromSystemCatalog = fromSystemCatalog;
	metaData = resultSet->getMetaData();
	sqldataOutOffsetPtr = (SQLLEN*) resultSet->getSqlDataOffsetPtr();

	if ( !statement->isActive() )
	{
		listBindOut->removeAll();
		implementationRowDescriptor->setDefaultImplDesc (metaData);
		applicationRowDescriptor->clearPrepared();
		rebindColumn();
	}
	else
		implementationRowDescriptor->updateDefinedOut();

	convert->setBindOffsetPtrFrom(sqldataOutOffsetPtr, NULL);
	numberColumns = resultSet->getColumnCount();
	enFetch = NoneFetch;
	eof = false;
	cancel = false;
	countFetched = 0;
	rowNumber = 0;
	forwardRowsFetched = 0;
	forwardRow = 0;
	keptRows.clear();
	closeCursorAtEnd = false;
	indicatorRowNumber = 0;
	lastRowsetSize = 0;
	rowsInRowset = 0;
	rowInRowset = 0;
	rowNumberParamArray = 0;

	if ( fromSystemCatalog )
	{
		setCursorRowCount(limitRowCount(resultSet->getCountRowsStaticCursor()));
	}
}

void OdbcStatement::rebindColumn()
{
	if ( !implementationRowDescriptor->headCount )
		return;

	int nCount = implementationRowDescriptor->headCount;
	int nCountApp = applicationRowDescriptor->headCount;
	DescRecord * record = applicationRowDescriptor->getDescRecord (0);

	if ( !record->isPrepared && record->isDefined )
	{	// set column 0
		DescRecord *imprec = implementationRowDescriptor->getDescRecord (0);
		imprec->dataPtr = &rowNumber;
		imprec->indicatorPtr = &indicatorRowNumber;
		record->initZeroColumn();
		bindOutputColumn ( 0, record );
	}

	for (int column = 1, columnApp = 1; column <= nCount && columnApp <= nCountApp; ++column,  ++columnApp)
	{
		record = applicationRowDescriptor->getDescRecord ( columnApp );

		if ( !record->isPrepared && record->isDefined )
		{
			SQLINTEGER bufferLength = record->length;
			bindOutputColumn ( columnApp, record);
			record->length = bufferLength;
		}
	}
}

void OdbcStatement::addBindColumn(int column, DescRecord * recordFrom, DescRecord * recordTo)
{
	CBindColumn bindCol(column, recordFrom, recordTo);

	int j = listBindOut->SearchAndInsert( &bindCol );
	if( j < 0 )
		(*listBindOut)[~j] = bindCol;
	else
		(*listBindOut)[j] = bindCol;
}

void OdbcStatement::delBindColumn(int column)
{
}

SQLRETURN OdbcStatement::sqlBindCol(int column, int targetType, SQLPOINTER targetValuePtr, SQLLEN bufferLength, SQLLEN * indPtr)
{
	clearErrors();

	if (column < 0)
		return sqlReturn (SQL_ERROR, "07009", "Invalid descriptor index");

	try
	{
		switch (targetType)
		{
		case SQL_C_CHAR:
		case SQL_C_WCHAR:
		case SQL_C_SHORT:
		case SQL_C_SSHORT:
		case SQL_C_USHORT:
		case SQL_C_LONG:
		case SQL_C_SLONG:
		case SQL_C_ULONG: // case SQL_C_BOOKMARK:
		case SQL_C_FLOAT:
		case SQL_C_DOUBLE:
		case SQL_C_BIT:
		case SQL_C_TINYINT:
		case SQL_C_STINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
		case SQL_C_BINARY: // case SQL_C_VARBOOKMARK:
		case SQL_C_DATE:
		case SQL_C_TIME:
		case SQL_C_TIMESTAMP:
		case SQL_C_NUMERIC:
		case SQL_DECIMAL:
		case SQL_TYPE_DATE:
		case SQL_TYPE_TIME:
		case SQL_TYPE_TIMESTAMP:
		case SQL_C_DEFAULT:
		case SQL_C_INTERVAL_YEAR:
		case SQL_C_INTERVAL_MONTH:
		case SQL_C_INTERVAL_DAY:
		case SQL_C_INTERVAL_HOUR:
		case SQL_C_INTERVAL_MINUTE:
		case SQL_C_INTERVAL_SECOND:
		case SQL_C_INTERVAL_YEAR_TO_MONTH:
		case SQL_C_INTERVAL_DAY_TO_HOUR:
		case SQL_C_INTERVAL_DAY_TO_MINUTE:
		case SQL_C_INTERVAL_DAY_TO_SECOND:
		case SQL_C_INTERVAL_HOUR_TO_MINUTE:
		case SQL_C_INTERVAL_HOUR_TO_SECOND:
		case SQL_C_INTERVAL_MINUTE_TO_SECOND:
		case SQL_C_GUID:
		case SQL_C_FB_INT128:
		case SQL_C_FB_DECFLOAT:
		case SQL_C_FB_TIME_TZ:
		case SQL_C_FB_TIMESTAMP_TZ:
			break;
			
		default:
			{
			JString msg;
			msg.Format ("Invalid application buffer type (%d)", targetType);
			LOG_MSG ((const char*) msg);
			LOG_MSG ("\n");
			return sqlReturn( SQL_ERROR, "HY003", (const char*)msg );
			}
		}

		DescRecord *record = applicationRowDescriptor->getDescRecord (column);

		record->parameterType = SQL_PARAM_OUTPUT;
		record->type = targetType;
		record->conciseType = targetType;
		record->dataPtr = targetValuePtr;
		record->indicatorPtr = indPtr;
		record->length = bufferLength;
		record->scale = 0;
		record->isDefined = true;
		record->isPrepared = false;
		record->sizeColumnExtendedFetch = bufferLength;

		if ( implementationRowDescriptor->isDefined() )
		{
			if ( column > implementationRowDescriptor->headCount )
				return sqlReturn (SQL_ERROR, "07009", "Invalid descriptor index");

			if ( !column )
			{
				DescRecord *imprec = implementationRowDescriptor->getDescRecord (column);
				imprec->dataPtr = &rowNumber;
				imprec->indicatorPtr = &indicatorRowNumber;
				record->initZeroColumn();
			}

			bindOutputColumn ( column, record);
			record->length = bufferLength;
		}

		if ( bulkInsert )
		{
			delete bulkInsert;
			bulkInsert = NULL;
		}
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

inline
void OdbcStatement::setZeroColumn(int column)
{
	CBindColumn * bindCol = listBindOut->GetHeadPosition();
	if ( bindCol && !bindCol->column )
		convert->setZeroColumn(bindCol->appRecord, column);
}

// Whether the program has to read a column of the result with SQLGetData
bool OdbcStatement::hasUnboundColumn( bool blob )
{
	for ( int column = 1; column <= numberColumns; ++column )
	{
		if ( column <= applicationRowDescriptor->headCount )
		{
			const DescRecord *record = applicationRowDescriptor->getDescRecord( column );
			if ( record->isDefined && record->dataPtr )
				continue;
		}
		if ( !blob || metaData->isBlobOrArray( column ) )
			return true;
	}
	return false;
}

inline
SQLRETURN OdbcStatement::fetchData( int nCountRow )
{
	SQLULEN rowCount = 0;
	SQLULEN *rowCountPt = implementationRowDescriptor->headRowsProcessedPtr ? implementationRowDescriptor->headRowsProcessedPtr
								: &rowCount;
	SQLUSMALLINT *statusPtr = implementationRowDescriptor->headArrayStatusPtr ? implementationRowDescriptor->headArrayStatusPtr
								: NULL;
	SQLLEN *&bindOffsetPtr = applicationRowDescriptor->headBindOffsetPtr;
	SQLLEN *bindOffsetPtrSave = bindOffsetPtr;

	auto handle_error = [&](const char* state, auto& ex) -> SQLRETURN
	{
		bindOffsetPtr = bindOffsetPtrSave;
		OdbcError* error = postError(state, ex);
		error->setRowNumber(rowNumber);
		return SQL_ERROR;
	};

	rowsInRowset = 0;
	rowNumber = forwardRowsFetched;		// SQLSetPos may have moved it
	forwardRow = 0;
	keptRows.clear();

	try
	{
		int nRow = 0;

		// The server has only sent the program on to the last row of the rowset. The others
		// are kept for SQLSetPos and SQLGetData, but not if every column is bound.
		const bool keepRows = !eof && nCountRow > 1 && hasUnboundColumn( false );
		const size_t rowLength = keepRows ? resultSet->getRowLength() : 0;
		auto keepRow = [&]()
		{
			if ( !keepRows )
				return;
			keptRows.resize( keptRows.size() + rowLength );
			resultSet->saveRow( keptRows.data() + keptRows.size() - rowLength );
		};

		if ( !eof )
			// In autocommit mode closing the cursor commits, and some blobs end with the transaction
			resultSet->setCloseAtEnd( !( keepRows && hasUnboundColumn( true ) ) );

		if ( !eof )
		{
			// SQL_ATTR_MAX_ROWS limits the whole result set, not one rowset
			int nRowLimit = nCountRow;
			if ( maxRows > 0 && nRowLimit > maxRows - forwardRowsFetched )
				nRowLimit = maxRows - forwardRowsFetched;

			int rowBindType = applicationRowDescriptor->headBindType;
			SQLLEN	bindOffsetPtrTmp = bindOffsetPtr ? *bindOffsetPtr : 0;
			bindOffsetPtr = &bindOffsetPtrTmp;

			if ( schemaFetchData )
			{
				convert->setBindOffsetPtrTo(bindOffsetPtr, bindOffsetPtr);
				while ( nRow < nRowLimit && (resultSet->*fetchNext)() )
				{
					++countFetched;
					++rowNumber; // Should stand only here!!!
					++forwardRowsFetched;
					keepRow();

					if ( fetchRetData == SQL_RD_ON )
						returnData();
					
					bindOffsetPtrTmp += rowBindType;
					++nRow;
				}
				if ( statusPtr && nRow )
					memset(statusPtr, SQL_ROW_SUCCESS, sizeof(*statusPtr) * nRow);
			}
			else // if ( schemaExtendedFetchData )
			{
				SQLLEN	bindOffset = bindOffsetPtrSave ? *bindOffsetPtrSave : 0;
				SQLLEN	bindOffsetPtrData = bindOffset;
				SQLLEN	bindOffsetPtrInd = bindOffset;
				convert->setBindOffsetPtrTo(&bindOffsetPtrData, &bindOffsetPtrInd);
				while ( nRow < nRowLimit && (resultSet->*fetchNext)() )
				{
					++countFetched;
					++rowNumber; // Should stand only here!!!
					++forwardRowsFetched;
					keepRow();

					if ( fetchRetData == SQL_RD_ON )
						returnDataFromExtendedFetch( nRow, bindOffset );
					
					bindOffsetPtrInd += sizeof(SQLLEN);
					++nRow;
				}
				if ( statusPtr && nRow )
					memset(statusPtr, SQL_ROW_SUCCESS, sizeof(*statusPtr) * nRow);
			}

			*rowCountPt = rowsInRowset = nRow;
			setZeroColumn(rowNumber);
			bindOffsetPtr = bindOffsetPtrSave;

			if( !nRow || nRow < nCountRow )
			{
				eof = true;
				if ( keepRows && nRow < nRowLimit )		// nextFetch may have left it open
				{
					if ( nRow )
						closeCursorAtEnd = true;
					else
						resultSet->close();
				}
				if( nRow && statusPtr )
				{
					SQLUSMALLINT * pt = statusPtr + nRow;
					SQLUSMALLINT * ptEnd = statusPtr + nCountRow;
					while ( pt < ptEnd )
						*pt++ = SQL_ROW_NOROW;
				}
				else if ( !nRow )
					return SQL_NO_DATA;
			}
		}
		else
		{
			*rowCountPt = 0;
			if ( closeCursorAtEnd )
			{
				closeCursorAtEnd = false;
				resultSet->close();
			}
			return SQL_NO_DATA;
		}
	}
	catch (const SQLException &ex)
	{
		return handle_error("HY000", ex);
	}
	catch (const std::exception &ex)
	{
		return handle_error("HY000", ex);
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlFetch()
{
	ServerCall call( this );
	clearErrors();

	if (!resultSet)
		return sqlReturn (SQL_ERROR, "24000", "Invalid cursor state");

	if (cancel)
	{
		releaseResultSet();
		return sqlReturn (SQL_ERROR, "HY008", "Operation canceled");
	}

	if( enFetch == NoneFetch )
	{
		enFetch = Fetch;
		schemaFetchData = getSchemaFetchData();
		rebindColumn();
		convert->setBindOffsetPtrFrom(sqldataOutOffsetPtr, NULL);
		isFetchStaticCursor = isStaticCursor();
	}

	if ( isFetchStaticCursor )
		return sqlFetchScrollCursorStatic( SQL_FETCH_NEXT, 1, applicationRowDescriptor->headArraySize );

	return fetchData( applicationRowDescriptor->headArraySize );
}

#ifdef DEBUG
const char *strDebOrientFetch[]=
{
	"",
	"SQL_FETCH_NEXT",
	"SQL_FETCH_FIRST",
	"SQL_FETCH_LAST",
	"SQL_FETCH_PRIOR",
	"SQL_FETCH_ABSOLUTE",
	"SQL_FETCH_RELATIVE",
	"",
	"SQL_FETCH_BOOKMARK",
	""
};
#endif

SQLRETURN OdbcStatement::sqlFetchScrollCursorStatic(int orientation, int offset, int rowsetSize)
{
	SQLLEN *&bindOffsetPtr = applicationRowDescriptor->headBindOffsetPtr;
	bool bFetchAbsolute;
	SQLULEN rowCount;
	SQLULEN *rowCountPt =	implementationRowDescriptor->headRowsProcessedPtr ? implementationRowDescriptor->headRowsProcessedPtr
							: &rowCount;

	*rowCountPt = 0;	// for every early return of SQL_NO_DATA below
	rowNumber = resultSet->getPosRowInSet();
	if ( rowInRowset )	// the next rowset is counted from the start of this one
		rowNumber -= rowInRowset - 1;
	rowInRowset = 0;
	rowsInRowset = 0;

	switch(orientation) 
	{
	case SQL_FETCH_RELATIVE: 
		if ( resultSet->isCurrRowsetStart() )
		{
			if ( !rowNumber && offset < 0 )
			{
				resultSet->beforeFirst();
				resultSet->setPosRowInSet(0);
				return SQL_NO_DATA;
			}

			int checkRow = rowNumber + offset;

			if ( rowNumber > 0 && checkRow < 0 )
			{
				if ( abs( offset ) > rowsetSize )
				{
					resultSet->beforeFirst();
					resultSet->setPosRowInSet(0);
					return SQL_NO_DATA;
				}
				rowNumber = 0;
				postError( "01S06", "Attempt to fetch before the result set returned the first rowset" );
			}
			else if ( checkRow > sqlDiagCursorRowCount )
			{
				resultSet->afterLast();
				resultSet->setPosRowInSet(sqlDiagCursorRowCount ? sqlDiagCursorRowCount - 1 : 0);
				return SQL_NO_DATA;
			}

			rowNumber = checkRow;
			break;
		}

		bFetchAbsolute = ( resultSet->isBeforeFirst() && offset > 0 ) || ( resultSet->isAfterLast() && offset < 0 );

		if ( !bFetchAbsolute )
		{
			if ( resultSet->isBeforeFirst() )
			{
				if ( offset <= 0 )
				{
					resultSet->beforeFirst();
					resultSet->setPosRowInSet(0);
					return SQL_NO_DATA;
				}
			}
			else if ( resultSet->isAfterLast() )
			{
				if ( offset >= 0 )
				{
					resultSet->afterLast();
					resultSet->setPosRowInSet(sqlDiagCursorRowCount ? sqlDiagCursorRowCount - 1 : 0);
					return SQL_NO_DATA;
				}
			}

			rowNumber += offset;
			break;
		}

	case SQL_FETCH_ABSOLUTE:
		if ( offset > 0 )
			rowNumber = offset - 1;
		else if( offset == -1 )
		{
			rowNumber = sqlDiagCursorRowCount - rowsetSize;
			if ( rowNumber < 0 )
				rowNumber = 0;
		}
		else if ( offset < 0 )
		{
			if( abs(offset) > sqlDiagCursorRowCount )
			{
				if ( abs(offset) > rowsetSize )
				{
					resultSet->beforeFirst();
					resultSet->setPosRowInSet(0);
					return SQL_NO_DATA;
				}

				rowNumber = 0;
				postError( "01S06", "Attempt to fetch before the result set returned the first rowset" );
			}
			else
				rowNumber = sqlDiagCursorRowCount + offset;
		}
		else if( !offset )
		{
			resultSet->beforeFirst();
			resultSet->setPosRowInSet(0);
			return SQL_NO_DATA;
		}
		else // if( offset > sqlDiagCursorRowCount )
		{
			resultSet->afterLast();
			resultSet->setPosRowInSet(sqlDiagCursorRowCount ? sqlDiagCursorRowCount - 1 : 0);
			return SQL_NO_DATA;
		}
		break;

	case SQL_FETCH_NEXT:
		if ( eof && rowNumber == sqlDiagCursorRowCount - 1 )
			return SQL_NO_DATA;

		rowNumber += lastRowsetSize;
		break;

	case SQL_FETCH_LAST:
		if( sqlDiagCursorRowCount )
		{
			rowNumber = sqlDiagCursorRowCount - rowsetSize;
			if ( rowNumber < 0 )
				rowNumber = 0;
		}
		break;

	case SQL_FETCH_FIRST:
		rowNumber = 0;
		break;

	case SQL_FETCH_PRIOR:
		if( sqlDiagCursorRowCount && rowNumber > 0 )
		{
			rowNumber -= rowsetSize;

			if ( resultSet->isAfterLast() )
				rowNumber++;

			if ( rowNumber < 0 )
			{
				rowNumber = 0;
				postError( "01S06", "Attempt to fetch before the result set returned the first rowset" );
			}
		}
		else
		{
			resultSet->beforeFirst();
			resultSet->setPosRowInSet(0);
			lastRowsetSize = 0;
			return SQL_NO_DATA;
		}
		break;
	
	case SQL_FETCH_BOOKMARK:
		if ( !fetchBookmarkPtr && enFetch == FetchScroll && connection->env->useAppOdbcVersion == SQL_OV_ODBC3 )
			return sqlReturn( SQL_ERROR, "HY111", "Invalid bookmark value" );

		if ( fetchBookmarkPtr )
			rowNumber = *(int*)fetchBookmarkPtr + offset - 1;
		else
			rowNumber = offset - 1;

		if ( rowNumber < 0 )
		{
			resultSet->beforeFirst();
			resultSet->setPosRowInSet(0);
			return SQL_NO_DATA;
		}

		if( rowNumber >= sqlDiagCursorRowCount )
		{
			resultSet->afterLast();
			resultSet->setPosRowInSet(sqlDiagCursorRowCount ? sqlDiagCursorRowCount - 1 : 0);
			return SQL_NO_DATA;
		}
		break;

	default:
		return sqlReturn (SQL_ERROR, "HY106", "Fetch type out of range");
	}

	lastRowsetSize = rowsetSize;

	if( rowNumber >= 0 && rowNumber < sqlDiagCursorRowCount )
	{
		int nRow = 0;
		const int firstRow = rowNumber;
		resultSet->setPosRowInSet(rowNumber);
		resultSet->currRowsetStart();
		rowsInRowset = MIN( rowsetSize, sqlDiagCursorRowCount - rowNumber );
		eof = false;

		if ( fetchRetData == SQL_RD_OFF )
		{
			convert->setBindOffsetPtrTo(bindOffsetPtr, bindOffsetPtr);
			setZeroColumn(rowNumber);
			*rowCountPt = 0;
		}
		else // if ( !eof )
		{
			SQLLEN	*bindOffsetPtrSave = bindOffsetPtr;
			SQLUSMALLINT *statusPtr = implementationRowDescriptor->headArrayStatusPtr ? implementationRowDescriptor->headArrayStatusPtr
										: NULL;
			SQLLEN	bindOffsetPtrTmp = bindOffsetPtr ? *bindOffsetPtr : 0;
			int rowBindType = applicationRowDescriptor->headBindType;

			bindOffsetPtr = &bindOffsetPtrTmp;
			resultSet->setCurrentRowInBufferStaticCursor(rowNumber);

			if ( schemaFetchData )
			{
				convert->setBindOffsetPtrTo(bindOffsetPtr, bindOffsetPtr);
				while ( nRow < rowsetSize && rowNumber < sqlDiagCursorRowCount )
				{
					resultSet->copyNextSqldaFromBufferStaticCursor();
					++countFetched;
					++rowNumber; // Should stand only here!!!

					returnData();

					bindOffsetPtrTmp += rowBindType;
					++nRow;
				}
				if ( statusPtr )
					memset(statusPtr, SQL_ROW_SUCCESS, sizeof(*statusPtr) * nRow);
			}
			else
			{
				SQLLEN	bindOffset = bindOffsetPtrSave ? *bindOffsetPtrSave : 0;
				SQLLEN	bindOffsetPtrData = bindOffset;
				SQLLEN	bindOffsetPtrInd = bindOffset;
				convert->setBindOffsetPtrTo(&bindOffsetPtrData, &bindOffsetPtrInd);
				while ( nRow < rowsetSize && rowNumber < sqlDiagCursorRowCount )
				{
					resultSet->copyNextSqldaFromBufferStaticCursor();
					++countFetched;
					++rowNumber; // Should stand only here!!!

					returnDataFromExtendedFetch( nRow, bindOffset );

					bindOffsetPtrInd += sizeof(SQLLEN);
					++nRow;
				}
				if ( statusPtr )
					memset(statusPtr, SQL_ROW_SUCCESS, sizeof(*statusPtr) * nRow);
			}
			
			*rowCountPt = nRow;
			bindOffsetPtr = bindOffsetPtrSave;

			if( !nRow || nRow < rowsetSize )
			{
				eof = !nRow || rowNumber == sqlDiagCursorRowCount;

				if( nRow && statusPtr )
				{
					SQLUSMALLINT * pt = statusPtr + nRow;
					SQLUSMALLINT * ptEnd = statusPtr + rowsetSize;
					while ( pt < ptEnd )
						*pt++ = SQL_ROW_NOROW;
				}
				else if ( !nRow && eof )
				{
					resultSet->afterLast();
					return SQL_NO_DATA;
				}
			}
		}

		rowNumber = firstRow + 1;	// a fetch puts the cursor on the first row of the rowset
		return sqlSuccess();
	}
	else if ( rowNumber < 0 )
	{
		rowNumber = 0;
		resultSet->beforeFirst();
	}
	else 
	{
		if( sqlDiagCursorRowCount )
		{
			rowNumber = sqlDiagCursorRowCount - 1;
			resultSet->afterLast();
		}
		else
		{
			rowNumber = 0;
			resultSet->beforeFirst();
		}
	}

	convert->setBindOffsetPtrTo(bindOffsetPtr, bindOffsetPtr);
	resultSet->setPosRowInSet(rowNumber);
	setZeroColumn(rowNumber);
	*rowCountPt = 0;

	return SQL_NO_DATA;
}

SQLRETURN OdbcStatement::sqlFetchScroll(int orientation, int offset)
{
	ServerCall call( this );
#ifdef DEBUG
	char strTmp[128];
	sprintf(strTmp,"\t%s : bookmark %i : offset %i\n",strDebOrientFetch[orientation],
								fetchBookmarkPtr ? *(int*)fetchBookmarkPtr : 0, offset);
	OutputDebugString(strTmp); 
#endif
	clearErrors();

	if (!resultSet)
		return sqlReturn (SQL_ERROR, "24000", "Invalid cursor state");

	if( enFetch == NoneFetch )
	{
		enFetch = FetchScroll;
		schemaFetchData = getSchemaFetchData();
		convert->setBindOffsetPtrFrom(sqldataOutOffsetPtr, NULL);
		isFetchStaticCursor = isStaticCursor();
	}

	if( cursorType == SQL_CURSOR_FORWARD_ONLY && orientation != SQL_FETCH_NEXT )
		return sqlReturn (SQL_ERROR, "HY106", "Fetch type out of range");

	if (cancel)
	{
		releaseResultSet();
		return sqlReturn (SQL_ERROR, "HY008", "Operation canceled");
	}

	if ( isFetchStaticCursor )
		return sqlFetchScrollCursorStatic( orientation, offset, applicationRowDescriptor->headArraySize );

	return fetchData( applicationRowDescriptor->headArraySize );
}

SQLRETURN OdbcStatement::sqlExtendedFetch(int orientation, int offset, SQLULEN *rowCountPointer, SQLUSMALLINT *rowStatusArray)
{
	ServerCall call( this );
	clearErrors();

	if (!resultSet)
		return sqlReturn (SQL_ERROR, "24000", "Invalid cursor state");

	if (cancel)
	{
		releaseResultSet();
		return sqlReturn (SQL_ERROR, "HY008", "Operation canceled");
	}

	if( cursorType == SQL_CURSOR_FORWARD_ONLY && orientation != SQL_FETCH_NEXT )
		return sqlReturn (SQL_ERROR, "HY106", "Fetch type out of range");

	if( enFetch == NoneFetch )
	{
		enFetch = ExtendedFetch;
		schemaFetchData = getSchemaFetchData();
		convert->setBindOffsetPtrFrom(sqldataOutOffsetPtr, NULL);
		isFetchStaticCursor = isStaticCursor();
	}

	// These arguments are valid for this call only and are independent of
	// SQL_ATTR_ROWS_FETCHED_PTR and SQL_ATTR_ROW_STATUS_PTR, which share the
	// same descriptor fields and must keep the application's values.
	SQLULEN *savedRowsProcessedPtr = implementationRowDescriptor->headRowsProcessedPtr;
	SQLUSMALLINT *savedArrayStatusPtr = implementationRowDescriptor->headArrayStatusPtr;

	implementationRowDescriptor->headRowsProcessedPtr = rowCountPointer;
	implementationRowDescriptor->headArrayStatusPtr = rowStatusArray;

	SQLRETURN ret = isFetchStaticCursor ? sqlFetchScrollCursorStatic( orientation, offset, (int)extendedRowsetSize )
										: fetchData( (int)extendedRowsetSize );

	implementationRowDescriptor->headRowsProcessedPtr = savedRowsProcessedPtr;
	implementationRowDescriptor->headArrayStatusPtr = savedArrayStatusPtr;

	return ret;
}

#ifdef DEBUG
const char *strDebOrientSetPos[]=
{
	"SQL_POSITION",
	"SQL_REFRESH",
	"SQL_UPDATE",
	"SQL_DELETE"
};
#endif

SQLRETURN OdbcStatement::sqlSetPos (SQLUSMALLINT row, SQLUSMALLINT operation, SQLUSMALLINT lockType)
{
#ifdef DEBUG
	char strTmp[128];
	const char *operationName = operation < sizeof(strDebOrientSetPos) / sizeof(strDebOrientSetPos[0])
								? strDebOrientSetPos[operation] : "UNKNOWN";
	sprintf(strTmp,"\t%s : current bookmark %i : row %i\n",operationName,
								fetchBookmarkPtr ? *(int*)fetchBookmarkPtr : 0, row );
	OutputDebugString(strTmp); 
#endif
	clearErrors();

	switch ( operation )
	{
	case SQL_POSITION:
		if( !resultSet || enFetch == NoneFetch )
			return sqlReturn( SQL_ERROR, "24000", "Invalid cursor state" );
		if( !row || !rowsInRowset )
			return sqlReturn( SQL_ERROR, "HY109", "Invalid cursor position" );
		if( row > rowsInRowset )
			return sqlReturn( SQL_ERROR, "HY107", "Row value out of range" );

		if( isFetchStaticCursor )
		{
			const int firstRow = resultSet->getPosRowInSet() - ( rowInRowset ? rowInRowset - 1 : 0 );
			rowInRowset = row;
			resultSet->setPosRowInSet( firstRow + row - 1 );
			rowNumber = firstRow + row;
		}
		else
		{
			// Without kept rows, SQLGetData refuses all but the last one
			if ( !keptRows.empty() )
				resultSet->restoreRow( keptRows.data() + keptRows.size() / rowsInRowset * ( row - 1 ) );
			forwardRow = row == rowsInRowset ? 0 : row;
			rowNumber = forwardRowsFetched - rowsInRowset + row;
		}

		++countFetched;		// SQLGetData begins again
		break;
	case SQL_REFRESH:
		return refreshRows( row, lockType );
	case SQL_UPDATE:
	case SQL_DELETE:
	case SQL_ADD:
		return sqlReturn( SQL_ERROR, "HYC00", "Optional feature not implemented" );
	default:
		return sqlReturn( SQL_ERROR, "HY092", "Invalid attribute/option identifier" );
	}

	return sqlSuccess();
}

// Writes a row of the rowset, or all of them if row is 0, to the bound columns again. The
// rows of a static cursor are in memory, and don't show later changes.
SQLRETURN OdbcStatement::refreshRows( int row, int lockType )
{
	ServerCall call( this );	// a blob is read from the server

	if ( lockType == SQL_LOCK_EXCLUSIVE || lockType == SQL_LOCK_UNLOCK )
		return sqlReturn( SQL_ERROR, "HYC00", "Optional feature not implemented" );
	if ( lockType != SQL_LOCK_NO_CHANGE )
		return sqlReturn( SQL_ERROR, "HY092", "Invalid attribute/option identifier" );
	if ( !resultSet || enFetch == NoneFetch )
		return sqlReturn( SQL_ERROR, "24000", "Invalid cursor state" );
	if ( !isFetchStaticCursor )
		return sqlReturn( SQL_ERROR, "HYC00", "Optional feature not implemented: the cursor is forward-only" );
	if ( !rowsInRowset )
		return sqlReturn( SQL_ERROR, "HY109", "Invalid cursor position" );
	if ( row > rowsInRowset )
		return sqlReturn( SQL_ERROR, "HY107", "Row value out of range" );

	const int firstRow = resultSet->getPosRowInSet() - ( rowInRowset ? rowInRowset - 1 : 0 );
	const int current = row ? row : rowInRowset ? rowInRowset : 1;
	const SQLUSMALLINT *operations = row ? NULL : applicationRowDescriptor->headArrayStatusPtr;
	SQLLEN *&bindOffsetPtr = applicationRowDescriptor->headBindOffsetPtr;
	SQLLEN *const savedOffsetPtr = bindOffsetPtr;
	const SQLLEN bindOffset = savedOffsetPtr ? *savedOffsetPtr : 0;
	SQLLEN dataOffset = bindOffset;
	SQLLEN indicatorOffset = bindOffset;
	SQLRETURN ret = SQL_SUCCESS;

	if ( fetchRetData == SQL_RD_ON )
	{
		try
		{
			if ( schemaFetchData )
			{
				bindOffsetPtr = &dataOffset;
				convert->setBindOffsetPtrTo( &dataOffset, &dataOffset );
			}
			else
				convert->setBindOffsetPtrTo( &dataOffset, &indicatorOffset );

			for ( int n = row ? row - 1 : 0; n < ( row ? row : rowsInRowset ); ++n )
			{
				if ( operations && operations[n] == SQL_ROW_IGNORE )
					continue;

				resultSet->setCurrentRowInBufferStaticCursor( firstRow + n );
				resultSet->copyNextSqldaFromBufferStaticCursor();
				++countFetched;
				rowNumber = firstRow + n + 1;

				if ( schemaFetchData )
				{
					dataOffset = bindOffset + (SQLLEN)applicationRowDescriptor->headBindType * n;
					returnData();
				}
				else
				{
					indicatorOffset = bindOffset + (SQLLEN)sizeof(SQLLEN) * n;
					returnDataFromExtendedFetch( n, bindOffset );
				}
			}
		}
		catch ( const SQLException &ex )
		{
			postError( "HY000", ex );
			ret = SQL_ERROR;
		}
		catch ( const std::exception &ex )
		{
			postError( "HY000", ex );
			ret = SQL_ERROR;
		}

		bindOffsetPtr = savedOffsetPtr;
		convert->setBindOffsetPtrTo( bindOffsetPtr, bindOffsetPtr );
	}

	rowInRowset = current;
	resultSet->setPosRowInSet( firstRow + current - 1 );
	rowNumber = firstRow + current;
	++countFetched;		// SQLGetData begins again

	return ret == SQL_SUCCESS ? (SQLRETURN)sqlSuccess() : ret;
}

SQLRETURN OdbcStatement::sqlBulkOperations( int operation )
{
	ServerCall call( this );
	SQLRETURN ret = SQL_SUCCESS;
	clearErrors();

	if ( !resultSet )
		return sqlReturn( SQL_ERROR, "24000", "Invalid cursor state" );

	auto handle_error = [&](const char* state, auto& ex) -> SQLRETURN
	{
		if (bulkInsert)
		{
			if (bulkInsert->infoPosted)
				*this << bulkInsert;

			bulkInsert->statement->rollbackLocal();
			sqlDiagRowCount = 0;	// no row is left
		}

		postError(state, ex);
		return SQL_ERROR;
	};

	try
	{
		switch ( operation )
		{
		case SQL_ADD:
			if ( !bulkInsert )
			{
				JString	sqlInsertString;
				int column;
				int count;
				OdbcDesc *& ird = implementationRowDescriptor;
				StatementMetaData *metaData = ird->metaDataOut;
				int columnCount = ird->metaDataOut->getColumnCount();

				connection->allocHandle( SQL_HANDLE_STMT, (SQLHANDLE*)&bulkInsert );
				
				*bulkInsert->applicationParamDescriptor = *applicationRowDescriptor;
				*bulkInsert->implementationParamDescriptor = *implementationRowDescriptor;

				OdbcDesc *appDesc = bulkInsert->applicationParamDescriptor;
				DescRecord *record;

				sqlInsertString = "INSERT INTO ";
				sqlInsertString += metaData->getTableName( 1 );
				sqlInsertString += "( ";

				for ( count = 0, column = 1; column <= columnCount; column++ )
				{
					record = appDesc->getDescRecord( column );

					if ( record->indicatorPtr && *record->indicatorPtr == SQL_COLUMN_IGNORE )
						continue;

					if ( count++ )
						sqlInsertString += ", ";

					sqlInsertString += metaData->getColumnName( column );
				}

				sqlInsertString += ") values (";

				for ( count = 0, column = 1; column <= columnCount; column++ )
				{
					record = appDesc->getDescRecord( column );

					if ( record->indicatorPtr && *record->indicatorPtr == SQL_COLUMN_IGNORE )
						continue;

					if ( count++ )
						sqlInsertString += ", ";

					sqlInsertString += "?";
				}

				sqlInsertString += ")";

				JString	sqlTransactionString =
						 "DECLARE TRANSACTION LOCAL\n"
						 "READ WRITE\n"
						 "ISOLATION LEVEL\n"
						 "READ COMMITTED NO RECORD_VERSION NO WAIT\n";
								
				ret = bulkInsert->sqlExecDirect( (SQLCHAR*)(const char*)sqlTransactionString,
												sqlTransactionString.length() );
				if ( !SQL_SUCCEEDED( ret ) )
					return ret;

				if ( connection->autoCommit )
					bulkInsert->statement->switchTransaction( true );

				ret = bulkInsert->sqlPrepare( (SQLCHAR*)(const char*)sqlInsertString,
											  sqlInsertString.length() );
				if ( !SQL_SUCCEEDED( ret ) )
					return ret;
			}
			else
			{
				bulkInsert->statement->switchTransaction( connection->autoCommit );
				bulkInsert->clearErrors();
			}

			// The size of the rowset that is in effect
			bulkInsert->applicationParamDescriptor->headArraySize
				= enFetch == ExtendedFetch ? (SQLUINTEGER)extendedRowsetSize : applicationRowDescriptor->headArraySize;

			bulkInsert->parameterNeedData = 0;
			ret = bulkInsert->executeStatementParamArray();
			if ( !SQL_SUCCEEDED( ret ) )
			{
				bulkInsert->statement->rollbackLocal();
				return ret;
			}

			if ( connection->autoCommit )
				bulkInsert->statement->commitLocal();

			sqlDiagRowCount = bulkInsert->sqlDiagRowCount;

			if ( bulkInsert->infoPosted )
				*this << bulkInsert;

			return sqlSuccess();

		case SQL_FETCH_BY_BOOKMARK:
			if ( isStaticCursor() )
				return sqlFetchScrollCursorStatic( SQL_FETCH_BOOKMARK, 0, applicationRowDescriptor->headArraySize );

		case SQL_UPDATE_BY_BOOKMARK:
		case SQL_DELETE_BY_BOOKMARK:
		default :
			return sqlReturn( SQL_ERROR, "IM001", (const char*)"Driver does not support this function" );
		}
	}
	catch (const SQLException &ex)
	{
		return handle_error("HY000", ex);
	}
	catch (const std::exception &ex)
	{
		return handle_error("HY000", ex);
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlSetScrollOptions (SQLUSMALLINT fConcurrency, SQLLEN crowKeyset, SQLUSMALLINT crowRowset)
{
	bool bOk;
    SQLUSMALLINT InfoType;
    SQLUINTEGER InfoValuePtr = 0;

	clearErrors();
	if ( checkCursorCanChange() != SQL_SUCCESS )
		return SQL_ERROR;

    switch( crowKeyset )
    {
      case SQL_SCROLL_FORWARD_ONLY:
        InfoType = SQL_FORWARD_ONLY_CURSOR_ATTRIBUTES2;
        break;

      case SQL_SCROLL_STATIC:
        InfoType = SQL_STATIC_CURSOR_ATTRIBUTES2;
        break;

      // A static cursor is used instead of these
      case SQL_SCROLL_KEYSET_DRIVEN:
      case SQL_SCROLL_DYNAMIC:
        InfoType = SQL_STATIC_CURSOR_ATTRIBUTES2;
        break;

      default:
        if ( crowKeyset > crowRowset )
            InfoType = SQL_STATIC_CURSOR_ATTRIBUTES2;
        else
			return sqlReturn (SQL_ERROR, "S1107", "Row value out of range");
        break;
    }

    connection->sqlGetInfo (InfoType, &InfoValuePtr, sizeof(InfoValuePtr), 0);

	bOk = false;

	switch( fConcurrency )
	{
	case SQL_CONCUR_READ_ONLY:
		if ( InfoValuePtr & SQL_CA2_READ_ONLY_CONCURRENCY )
			bOk = true;
		break;
	case SQL_CONCUR_LOCK:
		if ( InfoValuePtr & SQL_CA2_LOCK_CONCURRENCY )
			bOk = true;
		break;
	case SQL_CONCUR_ROWVER:
		if ( InfoValuePtr & SQL_CA2_OPT_ROWVER_CONCURRENCY )
			bOk = true;
		break;
	case SQL_CONCUR_VALUES:
		if ( InfoValuePtr & SQL_CA2_OPT_VALUES_CONCURRENCY )
			bOk = true;
		break;
	default:
		return sqlReturn (SQL_ERROR, "S1108", "Concurrency option out of range");
	}

	if ( bOk == false )
		return sqlReturn (SQL_ERROR, "S1C00", "Driver not capable");

	if ( crowKeyset > crowRowset )
		sqlSetStmtAttr(SQL_ATTR_CURSOR_TYPE, (SQLPOINTER)SQL_CURSOR_KEYSET_DRIVEN, 0);
	else
	{
		SQLPOINTER ptr;
		if (crowKeyset < 0)
			ptr = (SQLPOINTER)-crowKeyset;
		else
			ptr = (SQLPOINTER)crowKeyset;
		sqlSetStmtAttr(SQL_ATTR_CURSOR_TYPE, ptr, 0);
	}

	sqlSetStmtAttr(SQL_ATTR_CONCURRENCY, (SQLPOINTER)fConcurrency, 0);

	if ( crowKeyset > 0 )
		sqlSetStmtAttr(SQL_ATTR_KEYSET_SIZE, (SQLPOINTER)crowKeyset, 0);
	sqlSetStmtAttr(SQL_ROWSET_SIZE, (SQLPOINTER)(SQLULEN)crowRowset, 0);

	if ( crowKeyset > crowRowset || crowKeyset == SQL_SCROLL_KEYSET_DRIVEN || crowKeyset == SQL_SCROLL_DYNAMIC )
		postError( "01S02", "Option value changed: a static cursor is used" );

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlColumns(SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * table, int tableLength, SQLCHAR * column, int columnLength)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	std::deque<std::string> temp;

	const char *cat = getString (temp, catalog, catLength, NULL);
	const char *scheme = getString (temp, schema, schemaLength, NULL);
	const char *tbl = getString (temp, table, tableLength, NULL);
	const char *col = getString (temp, column, columnLength, NULL);

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->getColumns (cat, scheme, tbl, col));
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlFreeStmt(int option)
{
	clearErrors();
	convert->setBindOffsetPtrFrom(NULL, NULL);
	convert->setBindOffsetPtrTo(NULL, NULL);

	try
	{
		switch (option)
		{
		case SQL_CLOSE:
			setPreCursorName = false;
			endOutputStream();
			releaseResultSet();
			statement->close();
			implementationParamDescriptor->setDefined( false );
			implementationParamDescriptor->clearPrepared();
			applicationParamDescriptor->clearPrepared();
			break;

		case SQL_UNBIND:
			releaseBindings();
			break;

		case SQL_RESET_PARAMS:
			releaseParameters();
			break;
		
		case SQL_DROP:
			statement->release();
			break;
		}
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

void OdbcStatement::releaseBindings()
{
	applicationRowDescriptor->removeRecords();
	listBindOut->removeAll();
	if ( applicationRowDescriptor != saveApplicationRowDescriptor )
		connection->descriptorChanged( applicationRowDescriptor );	// others can use it too
	enFetch = NoneFetch;

	if ( implementationGetDataDescriptor )
	{
		delete implementationGetDataDescriptor;
		implementationGetDataDescriptor = NULL;
		delete listBindGetData;
		listBindGetData = NULL;
	}

	if ( bulkInsert )
	{
		delete bulkInsert;
		bulkInsert = NULL;
	}
}

void OdbcStatement::releaseParameters()
{
	listBindIn->removeAll();

	if ( statement->isActiveProcedure() )
		listBindOut->removeAll();

	implementationParamDescriptor->setDefined( false );
	implementationParamDescriptor->clearPrepared();
	applicationParamDescriptor->removeRecords();
	if ( applicationParamDescriptor != saveApplicationParamDescriptor )
		connection->descriptorChanged( applicationParamDescriptor );
}

SQLRETURN OdbcStatement::sqlStatistics(SQLCHAR * catalog, int catLength, 
									 SQLCHAR * schema, int schemaLength, 
									 SQLCHAR * table, int tableLength, 
									 int unique, int reservedSic)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	std::deque<std::string> temp;

	const char *cat = getString (temp, catalog, catLength, NULL);
	const char *scheme = getString (temp, schema, schemaLength, NULL);
	const char *tbl = getString (temp, table, tableLength, NULL);

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->getIndexInfo (cat, scheme, tbl, 
										unique == SQL_INDEX_UNIQUE, 
										reservedSic == SQL_QUICK));
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlPrimaryKeys(SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * table, int tableLength)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	std::deque<std::string> temp;

	const char *cat = getString (temp, catalog, catLength, NULL);
	const char *scheme = getString (temp, schema, schemaLength, NULL);
	const char *tbl = getString (temp, table, tableLength, NULL);

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->getPrimaryKeys (cat, scheme, tbl));
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlForeignKeys (SQLCHAR * pkCatalog, int pkCatLength, 
								       SQLCHAR * pkSchema, int pkSchemaLength, 
									   SQLCHAR * pkTable, int pkTableLength, 
									   SQLCHAR * fkCatalog, int fkCatalogLength, 
									   SQLCHAR * fkSchema, int fkSchemaLength, 
									   SQLCHAR * fkTable, int fkTableLength)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	std::deque<std::string> temp;

	const char *pkCat = getString (temp, pkCatalog, pkCatLength, NULL);
	const char *pkScheme = getString (temp, pkSchema, pkSchemaLength, NULL);
	const char *pkTbl = getString (temp, pkTable, pkTableLength, NULL);
	const char *fkCat = getString (temp, fkCatalog, fkCatalogLength, NULL);
	const char *fkScheme = getString (temp, fkSchema, fkSchemaLength, NULL);
	const char *fkTbl = getString (temp, fkTable, fkTableLength, NULL);

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->getCrossReference (pkCat, pkScheme,pkTbl,fkCat,fkScheme,fkTbl));
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlNumResultCols(SWORD * columns)
{
	clearErrors();

	if ( columns )
		*columns = numberColumns;

	return SQL_SUCCESS;
}

SQLRETURN OdbcStatement::sqlNumParams(SWORD * params)
{
	clearErrors();
	
	if ( statement->isActive() )
		try
		{
			if( params )
			{
				*params = statement->getNumParams();

				if ( statement->isActiveProcedure() )
					*params += outputMarkers;
				else if ( isReturnValueBound() )
					++*params;
			}
		}
		catch (const SQLException &ex)
		{
			postError ("HY000", ex);
			return SQL_ERROR;
		}
		catch (const std::exception &ex)
		{
			postError ("HY000", ex);
			return SQL_ERROR;
		}
	else if( params )
		*params = 0;

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlDescribeCol(int col, 
									  SQLCHAR * colName, int nameSize, SWORD * nameLength, 
									  SWORD * sqlType, 
									  SQLULEN * precision, 
									  SWORD * scale, 
									  SWORD * nullable)
{
	clearErrors();

	if (nameSize < 0)
		return sqlReturn (SQL_ERROR, "HY090", "Invalid string or buffer length");

	try
	{
		int realSqlType;
		StatementMetaData *metaData = getStatementMetaDataIRD();

		if ( col > metaData->getColumnCount() )
			return sqlReturn (SQL_ERROR, "07009", "Invalid descriptor index");

		const char *name = metaData->getColumnLabel (col);
		setString (name, colName, nameSize, nameLength);
		if (sqlType)
			*sqlType = metaData->getColumnType (col, realSqlType);
		if (precision)
			*precision = metaData->getPrecision (col);
		if (scale)
			*scale = metaData->getScale (col);
		if (nullable)
			*nullable = (metaData->isNullable (col)) ? SQL_NULLABLE : SQL_NO_NULLS;
#ifdef DEBUG
		char tempDebugStr [128];
		sprintf (tempDebugStr, "Column %.2d %31s has type %.3d, scale %.3d, precision %.3d \n", 
				col,
				metaData->getColumnLabel(col),
				metaData->getColumnType (col, realSqlType),
				metaData->getScale (col),
				metaData->getPrecision (col)
				);
		OutputDebugString (tempDebugStr);
#endif
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::prepareGetData(int column, DescRecord *recordARD)
{
	if ( implementationRowDescriptor->isDefined() )
	{
		if ( column > implementationRowDescriptor->headCount )
			return sqlReturn (SQL_ERROR, "07009", "Invalid descriptor index");

		if ( !column )
		{
			DescRecord *imprec = implementationRowDescriptor->getDescRecord (column);
			imprec->dataPtr = &rowNumber;
			imprec->indicatorPtr = &indicatorRowNumber;
			recordARD->initZeroColumn();
		}
	}
	
	DescRecord *recordIRD = implementationRowDescriptor->getDescRecord(column);

	if( !column )
	{
		recordARD->setDefault ( recordIRD );
		recordARD->isZeroColumn = true;
		recordIRD->isZeroColumn = true;
	}
	else
	{
		if ( !recordIRD->isDefined )
			implementationRowDescriptor->defFromMetaDataOut(column,recordIRD);

		if( recordARD->conciseType == SQL_C_DEFAULT )
		{
			int length = recordARD->length;
			recordIRD->setDefault(recordARD);
			recordARD->length = length;
			recordARD->conciseType = implementationRowDescriptor->getDefaultFromSQLToConciseType(recordIRD->type, recordARD->length);
		}
	}

	recordARD->fnConv = convert->getAdressFunction(recordIRD,recordARD);

	if ( !recordARD->fnConv )
	{
		postError ("07006", "Restricted data type attribute violation");
		return SQL_ERROR;
	}

	(*listBindGetData)(column) = CBindColumn(column,recordIRD,recordARD);
	recordARD->isPrepared = true;

	return SQL_SUCCESS;
}

// How many bytes of a text or binary value fit into a buffer, without the terminator.
// For other types there is no limit.
static SQLLEN getRoomForData( int conciseType, SQLLEN bufferLength )
{
	switch ( conciseType )
	{
	case SQL_C_CHAR:
		return MAX( bufferLength - 1, 0 );
	case SQL_C_WCHAR:
		return MAX( bufferLength / (SQLLEN)sizeof( SQLWCHAR ) - 1, 0 ) * (SQLLEN)sizeof( SQLWCHAR );
	case SQL_C_BINARY:
		return MAX( bufferLength, 0 );
	}
	return ( std::numeric_limits<SQLLEN>::max )();
}

SQLRETURN OdbcStatement::sqlGetData(int column, int cType, PTR pointer, SQLLEN bufferLength, SQLLEN * indicatorPointer) try
{
	ServerCall call( this );
	clearErrors();

	if ( outputStreamed )
	{
		// When SQLParamData has sent the last input value, unixODBC lets the program read at
		// once. Otherwise a driver manager asks for another call of SQLParamData first.
		if ( currentStream < 0 && column == streamedParams[0].param )
			currentStream = 0;
		if ( currentStream < 0 )
			return sqlReturn( SQL_ERROR, "HY010", "Function sequence error: SQLParamData comes first" );
		if ( column != streamedParams[currentStream].param )
			return sqlReturn( SQL_ERROR, "07009", "Invalid descriptor index: another parameter is available" );
		if ( cType == SQL_APD_TYPE )
			cType = applicationParamDescriptor->getDescRecord( column )->conciseType;
		column = streamedParams[currentStream].column;
		convert->setBindOffsetPtrFrom( NULL, NULL );
	}

	if ( forwardRow && keptRows.empty() )
		return sqlReturn( SQL_ERROR, "HY109", "Invalid cursor position: the cursor is forward-only, and every column is bound" );

	if( !implementationGetDataDescriptor )
	{
		if ( !listBindGetData )
			listBindGetData = new ListBindColumn;
		else
			listBindGetData->removeAll();

		implementationGetDataDescriptor = connection->allocDescriptor (odtImplementationGetData);
		convert->setBindOffsetPtrFrom(sqldataOutOffsetPtr, NULL);
		implementationGetDataDescriptor->getDescRecord (implementationRowDescriptor->headCount, false);
	}

	DescRecord *record = implementationGetDataDescriptor->getDescRecord (column);
	bool continues = record->getDataFetched == countFetched;
	
	if ( record->callType != cType )
	{
		continues = false;
		record->parameterType = SQL_PARAM_OUTPUT;

		if ( cType == SQL_ARD_TYPE )
		{
			DescRecord *recordArd = applicationRowDescriptor->getDescRecord (column);
			*record = recordArd;
		}
//		else if ( cType == SQL_APD_TYPE )
//		{
//			DescRecord *recordApd = applicationParamDescriptor->getDescRecord (column);
//			*record = recordApd;
//		}
		else
		{
			record->type = cType;
			record->length = bufferLength;
			record->conciseType = cType;
		}

		record->callType = cType;

		if ( prepareGetData(column, record) )
			return SQL_ERROR;
	}
	else if ( !record->isPrepared && prepareGetData(column, record) )
		return SQL_ERROR;
	
	record->dataPtr = pointer;
	record->length = bufferLength;
	record->indicatorPtr = indicatorPointer;

	if ( fetchRetData == SQL_RD_ON )
	{
		if ( resultSet && isStaticCursor() )
			resultSet->getDataFromStaticCursor (column);

		try
		{
			CBindColumn &bindCol = (*listBindGetData)[column];
			convert->setBindOffsetPtrTo(NULL, NULL);

			// Only calls for the same row and type return the next part. What another
			// type or a bound column has read says nothing about this buffer.
			if ( !continues )
			{
				bindCol.impRecord->currentFetched = 0;
				record->getDataFetched = countFetched;
			}

			// The length is needed here even if the program doesn't ask for it
			const SQLLEN notSet = ( std::numeric_limits<SQLLEN>::min )();
			SQLLEN dataLength = notSet;
			int retcode;
			{
				struct RestorePointer	// also after an exception
				{
					SQLLEN *&pointer, *value;
					~RestorePointer() { pointer = value; }
				} restore = { record->indicatorPtr, indicatorPointer };

				record->indicatorPtr = &dataLength;
				retcode = (convert->*bindCol.appRecord->fnConv)(bindCol.impRecord,bindCol.appRecord);
			}

			if ( indicatorPointer && dataLength != notSet )
				*indicatorPointer = dataLength;

			if ( retcode )
			{
				if ( retcode == SQL_NO_DATA || retcode == SQL_ERROR )
					return retcode;
				return SQL_SUCCESS_WITH_INFO;
			}

			// The conversions say nothing when there is no room for any data. For bound
			// columns that stays so: programs bind them without a buffer to get the length.
			if ( dataLength > getRoomForData( record->conciseType, bufferLength ) )
				return sqlReturn( SQL_SUCCESS_WITH_INFO, "01004", "Data truncated" );
		}
		catch (const SQLException &ex)
		{
			postError ("HY000", ex);
			return SQL_ERROR;
		}
		catch (const std::exception &ex)
		{
			postError ("HY000", ex);
			return SQL_ERROR;
		}
	}

	return sqlSuccess();
}
catch (const std::bad_alloc&)
{
	return sqlReturn(SQL_ERROR, "HY001", "Memory allocation error");
}

// SQL_DIAG_DYNAMIC_FUNCTION and its code: what kind of statement was executed
void OdbcStatement::setDynamicFunction()
{
	static const struct
	{
		const char	*first, *second;	// how the statement begins
		const char	*name;
		int			code;
	} functions[] =
	{
		{ "SELECT", "", "SELECT CURSOR", SQL_DIAG_SELECT_CURSOR },
		{ "INSERT", "", "INSERT", SQL_DIAG_INSERT },
		{ "UPDATE", "", "UPDATE WHERE", SQL_DIAG_UPDATE_WHERE },
		{ "DELETE", "", "DELETE WHERE", SQL_DIAG_DELETE_WHERE },
		{ "EXECUTE", "PROCEDURE", "CALL", SQL_DIAG_CALL },
		{ "CREATE", "TABLE", "CREATE TABLE", SQL_DIAG_CREATE_TABLE },
		{ "CREATE", "VIEW", "CREATE VIEW", SQL_DIAG_CREATE_VIEW },
		{ "CREATE", "INDEX", "CREATE INDEX", SQL_DIAG_CREATE_INDEX },
		{ "CREATE", "DOMAIN", "CREATE DOMAIN", SQL_DIAG_CREATE_DOMAIN },
		{ "ALTER", "TABLE", "ALTER TABLE", SQL_DIAG_ALTER_TABLE },
		{ "ALTER", "DOMAIN", "ALTER DOMAIN", SQL_DIAG_ALTER_DOMAIN },
		{ "DROP", "TABLE", "DROP TABLE", SQL_DIAG_DROP_TABLE },
		{ "DROP", "VIEW", "DROP VIEW", SQL_DIAG_DROP_VIEW },
		{ "DROP", "INDEX", "DROP INDEX", SQL_DIAG_DROP_INDEX },
		{ "DROP", "DOMAIN", "DROP DOMAIN", SQL_DIAG_DROP_DOMAIN },
		{ "GRANT", "", "GRANT", SQL_DIAG_GRANT },
		{ "REVOKE", "", "REVOKE", SQL_DIAG_REVOKE },
	};

	const char *text = sqlPrepareString;
	std::string words[2];

	for ( std::string& word : words )
	{
		for ( ;; )
		{
			while ( *text && isspace( (unsigned char)*text ) )
				++text;

			const char *end = !strncmp( text, "--", 2 ) ? strchr( text, '\n' )
							: !strncmp( text, "/*", 2 ) ? strstr( text + 2, "*/" ) : NULL;
			if ( !end )
				break;
			text = end + ( *end == '*' ? 2 : 1 );
		}

		while ( isalpha( (unsigned char)*text ) )
			word += (char)toupper( (unsigned char)*text++ );
	}

	sqlDiagDynamicFunction = NULL;
	sqlDiagDynamicFunctionCode = SQL_DIAG_UNKNOWN_STATEMENT;

	for ( const auto& function : functions )
		if ( words[0] == function.first && ( !*function.second || words[1] == function.second ) )
		{
			sqlDiagDynamicFunction = function.name;
			sqlDiagDynamicFunctionCode = function.code;
			return;
		}

	if ( statement->isActiveSelect() )	// WITH ...
	{
		sqlDiagDynamicFunction = functions[0].name;
		sqlDiagDynamicFunctionCode = functions[0].code;
	}
}

SQLRETURN OdbcStatement::sqlExecute()
{
	ServerCall call( this );
	clearErrors();
	int retcode;

	try
	{
		enFetch = NoneFetch;
		releaseResultSet();
		parameterNeedData = 0;
		updateCountParamArray = -1;
		if ( (retcode = updateReturnValue()) != SQL_SUCCESS && retcode != SQL_SUCCESS_WITH_INFO )
			return retcode;
		if ( statement->isActiveModify() && applicationParamDescriptor->headArraySize > 1
			&& execute != &OdbcStatement::executeStatementParamArray )
			retcode = executeStatementParamArray();
		else
			retcode = executeParamSet();
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		retcode = SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		retcode = SQL_ERROR;
	}

	if (retcode && retcode != SQL_SUCCESS_WITH_INFO && retcode != SQL_PARAM_DATA_AVAILABLE)
		return retcode;

	setDynamicFunction();
	return retcode == SQL_PARAM_DATA_AVAILABLE ? retcode : sqlSuccess();
}

SQLRETURN OdbcStatement::sqlExecDirect(SQLCHAR * sql, int sqlLength)
{
	ServerCall call( this );
	int retcode = sqlPrepare (sql, sqlLength);
	preparedByProgram = false;
	if (retcode && retcode != SQL_SUCCESS_WITH_INFO)
		return retcode;
	try
	{
		enFetch = NoneFetch;
		parameterNeedData = 0;
		updateCountParamArray = -1;
		if ( statement->isActiveModify() && applicationParamDescriptor->headArraySize > 1
			&& execute != &OdbcStatement::executeStatementParamArray )
			retcode = executeStatementParamArray();
		else
			retcode = executeParamSet();
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	if (retcode && retcode != SQL_SUCCESS_WITH_INFO && retcode != SQL_PARAM_DATA_AVAILABLE)
		return retcode;

	setDynamicFunction();
	return retcode == SQL_PARAM_DATA_AVAILABLE ? retcode : sqlSuccess();		
}

// What the program has bound for an input value of the statement
DescRecord * OdbcStatement::getInputRecord( int input )
{
	return applicationParamDescriptor->getDescRecord( input + implementationParamDescriptor->isReturnValueFirst );
}

void OdbcStatement::rebindParam ( bool initAttrDataAtExec )
{
	int nCount = implementationParamDescriptor->metaDataIn->getColumnCount();
	int nCountApp = applicationParamDescriptor->headCount;

	for (int paramApp = 1 + implementationParamDescriptor->isReturnValueFirst, param = 1; param <= nCount && paramApp <= nCountApp; ++param, ++paramApp)
	{
		DescRecord * recordApp = applicationParamDescriptor->getDescRecord ( paramApp );
		if ( !recordApp->isPrepared && recordApp->isDefined )
			bindInputOutputParam ( paramApp, recordApp );

		if ( initAttrDataAtExec )
		{
			SQLLEN * length;

			if ( !recordApp->indicatorPtr || !applicationParamDescriptor->headBindOffsetPtr )
				length = recordApp->indicatorPtr;
			else
				length = (SQLLEN*)((char*)recordApp->indicatorPtr + *applicationParamDescriptor->headBindOffsetPtr);
	
			recordApp->data_at_exec = length && 
				(*length == SQL_DATA_AT_EXEC || *length <= SQL_LEN_DATA_AT_EXEC_OFFSET);
			recordApp->startedTransfer = false;
			recordApp->dataOffset = 0;
		}
	}
}

void OdbcStatement::addBindParam(int param, DescRecord * recordFrom, DescRecord * recordTo)
{
	CBindColumn bindCol(param, recordFrom, recordTo);

	int j = listBindIn->SearchAndInsert( &bindCol );
	if( j < 0 )
		(*listBindIn)[-j-1] = bindCol;
	else
		(*listBindIn)[j] = bindCol;
}

void OdbcStatement::delBindParam(int param)
{

}

SQLRETURN OdbcStatement::sqlDescribeParam(int parameter, SWORD * sqlType, SQLULEN * precision, SWORD * scale, SWORD * nullable)
{
	clearErrors();

	if ( !statement->isActive() )
		return sqlReturn (SQL_ERROR, "HY010", "Function sequence error");

	if ( parameter < 1 )
		return sqlReturn (SQL_ERROR, "07009", "Invalid descriptor index");

	OdbcDesc *& ipd = implementationParamDescriptor;
	StatementMetaData *metaData = ipd->metaDataIn;
	int paramCount = ipd->metaDataIn->getColumnCount();
	int realSqlType;

	if ( isReturnValueBound() )
		parameter = parameter == 1 ? paramCount + 1 : parameter <= paramCount + 1 ? parameter - 1 : parameter;

	if ( ( statement->isActiveProcedure() || isReturnValueBound() ) && parameter > paramCount )
	{
		metaData = implementationParamDescriptor->metaDataOut;
		parameter -= paramCount;

		if ( parameter > ipd->metaDataOut->getColumnCount() )
			return sqlReturn (SQL_ERROR, "07009", "Invalid descriptor index");
	}

	try
	{
		if (sqlType)
			*sqlType = metaData->getColumnType (parameter, realSqlType);

		if (precision)
			*precision = metaData->getPrecision (parameter);

		if (scale)
			*scale = metaData->getScale (parameter);

		if (nullable)
			*nullable = (metaData->isNullable (parameter)) ? SQL_NULLABLE : SQL_NO_NULLS;
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlSetParam (int parameter, int cType, int sqlType, int precision, int scale, PTR ptr, SQLLEN * length)
{	
	return sqlBindParameter (parameter, SQL_PARAM_INPUT_OUTPUT, cType, sqlType, precision, scale, ptr, SQL_SETPARAM_VALUE_MAX, length);
}

SQLRETURN OdbcStatement::sqlBindParameter(int parameter, int type, int cType, 
										int sqlType, int precision, int scale, 
										PTR ptr, int bufferLength, SQLLEN * length)
{
	clearErrors();

	if (parameter <= 0)
		return sqlReturn (SQL_ERROR, "S1093", "Invalid parameter number");

	switch ( type )
	{
	case SQL_PARAM_INPUT:
	case SQL_PARAM_OUTPUT:
	case SQL_PARAM_INPUT_OUTPUT:
	case SQL_PARAM_OUTPUT_STREAM:
	case SQL_PARAM_INPUT_OUTPUT_STREAM:
		break;

	default:
		return sqlReturn (SQL_ERROR, "HY105", "Invalid parameter type");
	}

	int parametersNeeded = parameter;

	try
	{
		if (cType == SQL_C_DEFAULT)
			switch (sqlType)
			{
			 case SQL_CHAR:
			 case SQL_VARCHAR:
			 case SQL_LONGVARCHAR:
			 case SQL_DECIMAL:
			 case SQL_NUMERIC:
				cType = SQL_C_CHAR;
				break;
			 case SQL_WCHAR:
			 case SQL_WVARCHAR:
			 case SQL_WLONGVARCHAR:
				// MSACCESS HACK!!!!
				if (connection->connection->isMsAccess())
				{
					cType = SQL_C_CHAR;
				}
				else
				{
					cType = SQL_C_WCHAR;
				}
				break;
			 case SQL_BIT:
			 case SQL_BOOLEAN:
				cType = SQL_C_BIT;
				break;
			 case SQL_TINYINT:
				cType = SQL_C_STINYINT;
				break;
			 case SQL_SMALLINT:
				cType = SQL_C_SSHORT;
				break;
			 case SQL_INTEGER:
				cType = SQL_C_SLONG;
				break;
			 case SQL_BIGINT:
				cType = SQL_C_CHAR;
				break;
			 case SQL_REAL:
				cType = SQL_C_FLOAT;
				break;
			 case SQL_FLOAT:
			 case SQL_DOUBLE:
				cType = SQL_C_DOUBLE;
				break;
			 case SQL_BINARY:
			 case SQL_VARBINARY:
			 case SQL_LONGVARBINARY:
				cType = SQL_C_BINARY;
				break;
			 case SQL_DATE:
				cType = SQL_C_DATE;
				break;
			 case SQL_TIME:
				cType = SQL_C_TIME;
				break;
			 case SQL_TIMESTAMP:
				cType = SQL_C_TIMESTAMP;
				break;
			 case SQL_TYPE_DATE:
				cType = SQL_C_TYPE_DATE;
				break;
			 case SQL_TYPE_TIME:
				cType = SQL_C_TYPE_TIME;
				break;
			 case SQL_TYPE_TIMESTAMP:
				cType = SQL_C_TYPE_TIMESTAMP;
				break;
			case SQL_INTERVAL_YEAR:
				cType = SQL_C_INTERVAL_YEAR;
				break;
			case SQL_INTERVAL_MONTH:
				cType = SQL_C_INTERVAL_MONTH;
				break;
			case SQL_INTERVAL_DAY:
				cType = SQL_C_INTERVAL_DAY;
				break;
			case SQL_INTERVAL_HOUR:
				cType = SQL_C_INTERVAL_HOUR;
				break;
			case SQL_INTERVAL_MINUTE:
				cType = SQL_C_INTERVAL_MINUTE;
				break;
			case SQL_INTERVAL_SECOND:
				cType = SQL_C_INTERVAL_SECOND;
				break;
			case SQL_INTERVAL_YEAR_TO_MONTH:
				cType = SQL_C_INTERVAL_YEAR_TO_MONTH;
				break;
			case SQL_INTERVAL_DAY_TO_HOUR:
				cType = SQL_C_INTERVAL_DAY_TO_HOUR;
				break;
			case SQL_INTERVAL_DAY_TO_MINUTE:
				cType = SQL_C_INTERVAL_DAY_TO_MINUTE;
				break;
			case SQL_INTERVAL_DAY_TO_SECOND:
				cType = SQL_C_INTERVAL_DAY_TO_SECOND;
				break;
			case SQL_INTERVAL_HOUR_TO_MINUTE:
				cType = SQL_C_INTERVAL_HOUR_TO_MINUTE;
				break;
			case SQL_INTERVAL_HOUR_TO_SECOND:
				cType = SQL_C_INTERVAL_HOUR_TO_SECOND;
				break;
			case SQL_INTERVAL_MINUTE_TO_SECOND:
				cType = SQL_C_INTERVAL_MINUTE_TO_SECOND;
				break;
			}

		switch (cType)
		{
		case SQL_C_CHAR:
		case SQL_C_WCHAR:
		case SQL_C_SHORT:
		case SQL_C_SSHORT:
		case SQL_C_USHORT:
		case SQL_C_LONG:
		case SQL_C_SLONG:
		case SQL_C_ULONG: // case SQL_C_BOOKMARK:
		case SQL_C_FLOAT:
		case SQL_C_DOUBLE:
		case SQL_C_BIT:
		case SQL_C_TINYINT:
		case SQL_C_STINYINT:
		case SQL_C_UTINYINT:
		case SQL_C_SBIGINT:
		case SQL_C_UBIGINT:
		case SQL_C_BINARY: // case SQL_C_VARBOOKMARK:
		case SQL_C_DATE:
		case SQL_C_TIME:
		case SQL_C_TIMESTAMP:
		case SQL_C_TYPE_DATE:
		case SQL_C_TYPE_TIME:
		case SQL_C_TYPE_TIMESTAMP:
		case SQL_C_NUMERIC:
		case SQL_DECIMAL:
		case SQL_C_INTERVAL_YEAR:
		case SQL_C_INTERVAL_MONTH:
		case SQL_C_INTERVAL_DAY:
		case SQL_C_INTERVAL_HOUR:
		case SQL_C_INTERVAL_MINUTE:
		case SQL_C_INTERVAL_SECOND:
		case SQL_C_INTERVAL_YEAR_TO_MONTH:
		case SQL_C_INTERVAL_DAY_TO_HOUR:
		case SQL_C_INTERVAL_DAY_TO_MINUTE:
		case SQL_C_INTERVAL_DAY_TO_SECOND:
		case SQL_C_INTERVAL_HOUR_TO_MINUTE:
		case SQL_C_INTERVAL_HOUR_TO_SECOND:
		case SQL_C_INTERVAL_MINUTE_TO_SECOND:
		case SQL_C_GUID:
		case SQL_C_FB_INT128:
		case SQL_C_FB_DECFLOAT:
		case SQL_C_FB_TIME_TZ:
		case SQL_C_FB_TIMESTAMP_TZ:
			break;

		default:
			return sqlReturn (SQL_ERROR, "S1C00", "Driver not capable");
		}

		DescRecord *record = applicationParamDescriptor->getDescRecord (parameter);

		switch (sqlType)
		{
		case SQL_DATE:
		case SQL_TYPE_DATE:
		case SQL_TIME:
		case SQL_TYPE_TIME:
		case SQL_TIMESTAMP:
		case SQL_TYPE_TIMESTAMP:
			record->type = sqlType;
			break;
		default:
			record->type = cType;
		}

		record->conciseType = cType;
		record->dataPtr = ptr;
		record->octetLength = bufferLength;
		record->length = bufferLength;
		record->sizeColumnExtendedFetch = bufferLength;
		record->octetLengthPtr = length;
		record->indicatorPtr = length;
		record->data_at_exec = false; // Is defined in the moment SQLExecute or SqlExecDirect
		record->startedTransfer = false;
		record->isDefined = true;
		record->isPrepared = false;

		DescRecord *imprec = implementationParamDescriptor->getDescRecord (parameter);

		imprec->parameterType = type; // SQL_PARAM_INPUT, SQL_PARAM_OUTPUT, SQL_PARAM_INPUT_OUTPUT
		imprec->type = sqlType;
		imprec->conciseType = sqlType;
		imprec->datetimeIntervalCode = 0;
		imprec->isDefined = false;
		imprec->isPrepared = false;
		imprec->isBoundParam = true;

		switch (sqlType)
		{
		 case SQL_TIME:
		 case SQL_TYPE_TIME:
		 case SQL_TIMESTAMP:
		 case SQL_TYPE_TIMESTAMP:
			 imprec->precision = scale;
		 case SQL_CHAR:
		 case SQL_VARCHAR:
		 case SQL_LONGVARCHAR:
		 case SQL_WCHAR:
		 case SQL_WVARCHAR:
		 case SQL_WLONGVARCHAR:
		 case SQL_BINARY:
		 case SQL_VARBINARY:
		 case SQL_LONGVARBINARY:
		 case SQL_DATE:
		 case SQL_TYPE_DATE:
			 imprec->length = precision;
			break;
		 case SQL_DECIMAL:
		 case SQL_NUMERIC:
			 imprec->scale = scale;
		 case SQL_REAL:
		 case SQL_FLOAT:
		 case SQL_DOUBLE:
			 imprec->precision = precision;
			 break;
		}

		switch (sqlType)
		{
		 case SQL_CHAR:
		 case SQL_VARCHAR:
		 case SQL_LONGVARCHAR:
		 case SQL_BINARY:
		 case SQL_VARBINARY:
		 case SQL_LONGVARBINARY:
			 imprec->octetLength = precision;
			 break;
		 case SQL_WCHAR:
		 case SQL_WVARCHAR:
		 case SQL_WLONGVARCHAR:
			 imprec->octetLength = precision * (int)sizeof( SQLWCHAR );
			 break;
		}

		if ( implementationParamDescriptor->isDefined() )
			implementationParamDescriptor->setDefined ( false );

		registrationOutParameter = false;
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

// Called without the connection's lock, usually from another thread
// True if the program sends or reads a parameter in parts, with SQLParamData
bool OdbcStatement::needsSqlParamData()
{
	OdbcDesc *apd = applicationParamDescriptor;
	const SQLLEN offset = apd->headBindOffsetPtr ? *apd->headBindOffsetPtr : 0;
	const SQLLEN step = apd->headBindType ? (SQLLEN)apd->headBindType : (SQLLEN)sizeof( SQLLEN );

	for ( int n = 1; n <= apd->headCount; ++n )
	{
		const int type = implementationParamDescriptor->getDescRecord( n )->parameterType;
		if ( isStreamedParamType( type ) )
			return true;

		const char *indicator = (const char*)apd->getDescRecord( n )->indicatorPtr;
		if ( !indicator || type == SQL_PARAM_OUTPUT )
			continue;
		for ( SQLUINTEGER row = 0; row < apd->headArraySize; ++row )
		{
			const SQLLEN length = *(const SQLLEN*)( indicator + offset + (SQLLEN)row * step );
			if ( length == SQL_DATA_AT_EXEC || length <= SQL_LEN_DATA_AT_EXEC_OFFSET )
				return true;
		}
	}
	return false;
}

bool OdbcStatement::isConnectionBusy()
{
	return connection->asyncCall.isPending();
}

// A driver can always do a call at once, even if SQL_ATTR_ASYNC_ENABLE is on
bool OdbcStatement::canExecuteAsync( SQLUSMALLINT functionId )
{
	if ( !asyncCall.enabled )
		return false;

	if ( connection->fullAsync )
		return true;

	// unixODBC (at least up to 2.3.14) mistakes the state of a statement after these functions
	// have returned SQL_STILL_EXECUTING. When SQLFetch then finds no more rows, the statement
	// can't be closed or freed any more.
	switch ( functionId )
	{
	case SQL_API_SQLFETCH:
	case SQL_API_SQLFETCHSCROLL:
	case SQL_API_SQLEXTENDEDFETCH:
	case SQL_API_SQLGETDATA:
	case SQL_API_SQLSETPOS:
	case SQL_API_SQLBULKOPERATIONS:
	case SQL_API_SQLMORERESULTS:
	case SQL_API_SQLPARAMDATA:
		return false;

	case SQL_API_SQLEXECDIRECT:
	case SQL_API_SQLEXECUTE:
		return !needsSqlParamData();
	}

	return true;
}

SQLRETURN OdbcStatement::startAsyncCall( SQLUSMALLINT functionId, std::function<SQLRETURN()> work )
{
	++connection->asyncCalls;
	const SQLRETURN ret = asyncCall.start( functionId, std::move( work ) );
	if ( !isBusy() )
		--connection->asyncCalls;
	return ret;
}

SQLRETURN OdbcStatement::pollAsyncCall( SQLUSMALLINT functionId )
{
	const SQLRETURN ret = asyncCall.poll( functionId );
	if ( !isBusy() )
		--connection->asyncCalls;
	return ret;
}

// SQLCancel came before the thread of the asynchronous call could begin
SQLRETURN OdbcStatement::cancelledBeforeStart( SQLUSMALLINT functionId )
{
	if ( functionId == SQL_API_SQLEXECUTE || functionId == SQL_API_SQLEXECDIRECT )
	{
		// The results of an earlier execution must not look like those of this one
		if ( implementationParamDescriptor->headRowsProcessedPtr )
			*implementationParamDescriptor->headRowsProcessedPtr = 0;
		if ( SQLUSMALLINT *status = implementationParamDescriptor->headArrayStatusPtr )
			for ( SQLUINTEGER n = 0; n < applicationParamDescriptor->headArraySize; ++n )
				status[n] = SQL_PARAM_UNUSED;
	}

	parameterNeedData = 0;
	waitingForData = false;
	needDataParamArray = false;
	if ( hasOutputStream() )
		sqlFreeStmt( SQL_CLOSE );
	clearErrors();
	return sqlReturn( SQL_ERROR, "HY008", "Operation canceled" );
}

SQLRETURN OdbcStatement::sqlCancel()
{
	std::unique_lock<std::mutex> lock( callMutex );
	if ( closed )
		return SQL_INVALID_HANDLE;
	const bool busy = isBusy();

	// The thread of the asynchronous call may still have to begin
	if ( busy )
		asyncCall.cancel();

	// The rest of an open cursor is given up, also if this call comes between two
	// fetches. The next execution clears it.
	cancel = true;

	if ( callDepth )
		interruptCall( lock );
	else if ( parameterNeedData && !busy )
	{
		// SQL_NEED_DATA was returned: give up this execution
		parameterNeedData = 0;
		waitingForData = false;
		needDataParamArray = false;
	}

	return SQL_SUCCESS;
}

SQLRETURN OdbcStatement::sqlProcedures(SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * proc, int procLength)
{
	ServerCall call( this );
	try
	{
		clearErrors();
		releaseStatement();
		std::deque<std::string> temp;

		const char *cat = getString (temp, catalog, catLength, NULL);
		const char *scheme = getString (temp, schema, schemaLength, NULL);
		const char *procedures = getString (temp, proc, procLength, NULL);

		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->getProcedures (cat, scheme, procedures));
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlProcedureColumns(SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * proc, int procLength, SQLCHAR * col, int colLength)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	std::deque<std::string> temp;

	const char *cat = getString (temp, catalog, catLength, NULL);
	const char *scheme = getString (temp, schema, schemaLength, NULL);
	const char *procedures = getString (temp, proc, procLength, NULL);
	const char *columns = getString (temp, col, colLength, NULL);

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->getProcedureColumns (cat, scheme, procedures, columns));
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlSetCursorName(SQLCHAR * name, int nameLength)
{
	clearErrors();
	std::deque<std::string> temp;

	cursorName = getString (temp, name, nameLength, NULL);

	try
	{
		if( statement->isActiveNone() )
			setPreCursorName = true;
		else
		{
			statement->setCursorName (cursorName);
			setPreCursorName = false;
		}
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlCloseCursor()
{
	clearErrors();

	// SQLFreeStmt(SQL_CLOSE) has no such error
	if ( !resultSet )
		return sqlReturn( SQL_ERROR, "24000", "Invalid cursor state" );

	try
	{
		setPreCursorName = false;
		releaseResultSet();
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlGetStmtAttr(int attribute, SQLPOINTER ptr, int bufferLength, SQLINTEGER * lengthPtr)
{
	clearErrors();
	intptr_t value;
	char *string = NULL;

	try
	{
		switch (attribute)
		{
		case SQL_FBGETSTMT_PLAN:
		case SQL_FBGETSTMT_TYPE:
		case SQL_FBGETSTMT_INFO:
			{
				int unused = 0;
				int *length = lengthPtr ? (int*)lengthPtr : &unused;
				const int rc = attribute == SQL_FBGETSTMT_PLAN ? statement->getStmtPlan (ptr, bufferLength, length)
							 : attribute == SQL_FBGETSTMT_TYPE ? statement->getStmtType (ptr, bufferLength, length)
							 : statement->getStmtInfoCountRecords (ptr, bufferLength, length);
				if ( rc < 0 )
					return sqlReturn (SQL_ERROR, "HY000", "Unable to read the statement information");
				return sqlSuccess();
			}

		case SQL_ATTR_APP_ROW_DESC:
			value = (intptr_t) applicationRowDescriptor;
			TRACE02(SQL_ATTR_APP_ROW_DESC,value);
			break;

		case SQL_ATTR_APP_PARAM_DESC:
			value = (intptr_t) applicationParamDescriptor;
			TRACE02(SQL_ATTR_APP_PARAM_DESC,value);
			break;

		case SQL_ATTR_IMP_ROW_DESC:
			value = (intptr_t) implementationRowDescriptor;
			TRACE02(SQL_ATTR_IMP_ROW_DESC,value);
			break;

		case SQL_ATTR_IMP_PARAM_DESC:
			value = (intptr_t) implementationParamDescriptor;
			TRACE02(SQL_ATTR_IMP_PARAM_DESC,value);
			break;

		case SQL_ATTR_CURSOR_TYPE:
			value = cursorType;
			TRACE02(SQL_ATTR_CURSOR_TYPE,value);
			break;

		case SQL_ATTR_CONCURRENCY:
			value = currency;
			TRACE02(SQL_ATTR_CONCURRENCY,value);
			break;

		case SQL_ATTR_ROW_ARRAY_SIZE:
			value = applicationRowDescriptor->headArraySize;
			TRACE02(SQL_ATTR_ROW_ARRAY_SIZE,value);
			break;

		case SQL_ROWSET_SIZE:
			value = extendedRowsetSize;
			TRACE02(SQL_ROWSET_SIZE,value);
			break;

		case SQL_ATTR_KEYSET_SIZE:
			value = keysetSize;
			TRACE02(SQL_ATTR_KEYSET_SIZE,value);
			break;

		case SQL_ATTR_MAX_ROWS:					// SQL_MAX_ROWS 1
			value = maxRows;
			TRACE02(SQL_ATTR_MAX_ROWS,value);
			break;
			
		case SQL_ATTR_MAX_LENGTH:
			value = maxLength;
			TRACE02(SQL_ATTR_MAX_LENGTH,value);
			break;

		case SQL_ATTR_QUERY_TIMEOUT:
			value = queryTimeout;
			TRACE02(SQL_ATTR_QUERY_TIMEOUT,value);
			break;

		case SQL_ATTR_ASYNC_ENABLE:
			value = asyncCall.enabled ? SQL_ASYNC_ENABLE_ON : SQL_ASYNC_ENABLE_OFF;
			TRACE02(SQL_ATTR_ASYNC_ENABLE,value);
			break;

		case SQL_ATTR_PARAM_BIND_TYPE:
			value = applicationParamDescriptor->headBindType;
			TRACE02(SQL_ATTR_PARAM_BIND_TYPE,value);
			break;

		case SQL_ATTR_RETRIEVE_DATA:
			value = fetchRetData;
			TRACE02(SQL_ATTR_RETRIEVE_DATA,value);
			break;

		case SQL_ATTR_ROW_NUMBER:
			value = rowNumber;
			TRACE02(SQL_ATTR_ROW_NUMBER,value);
			break;

		case SQL_ATTR_ROW_BIND_TYPE:
			value = applicationRowDescriptor->headBindType;
			TRACE02(SQL_ATTR_ROW_BIND_TYPE,value);
			break;

		case SQL_ATTR_ROW_STATUS_PTR:
			value = (intptr_t) implementationRowDescriptor->headArrayStatusPtr;
			TRACE02(SQL_ATTR_ROW_STATUS_PTR,value);
			break;

		case SQL_ATTR_ROWS_FETCHED_PTR:
			value = (intptr_t) implementationRowDescriptor->headRowsProcessedPtr;
			TRACE02(SQL_ATTR_ROWS_FETCHED_PTR,value);
			break;

		case SQL_ATTR_ROW_BIND_OFFSET_PTR:
			value = (intptr_t) applicationRowDescriptor->headBindOffsetPtr;
			TRACE02(SQL_ATTR_ROW_BIND_OFFSET_PTR,value);
			break;

		case SQL_ATTR_ROW_OPERATION_PTR:
			value = (intptr_t) applicationRowDescriptor->headArrayStatusPtr;
			TRACE02(SQL_ATTR_ROW_OPERATION_PTR,value);
			break;

		case SQL_ATTR_PARAMS_PROCESSED_PTR:
			value = (intptr_t) implementationParamDescriptor->headRowsProcessedPtr;
			TRACE02(SQL_ATTR_PARAMS_PROCESSED_PTR,value);
			break;

		case SQL_ATTR_PARAM_BIND_OFFSET_PTR:
			value = (intptr_t) applicationParamDescriptor->headBindOffsetPtr;
			TRACE02(SQL_ATTR_PARAM_BIND_OFFSET_PTR,value);
			break;

		case SQL_ATTR_PARAM_OPERATION_PTR:
			value = (intptr_t) applicationParamDescriptor->headArrayStatusPtr;
			TRACE02(SQL_ATTR_PARAM_OPERATION_PTR,value);
			break;

		case SQL_ATTR_PARAM_STATUS_PTR:
			value = (intptr_t) implementationParamDescriptor->headArrayStatusPtr;
			TRACE02(SQL_ATTR_PARAM_STATUS_PTR,value);
			break;

		case SQL_ATTR_CURSOR_SCROLLABLE:
			value = cursorScrollable;
			TRACE02(SQL_ATTR_CURSOR_SCROLLABLE,value);
			break;

		case SQL_ATTR_USE_BOOKMARKS:
			value = useBookmarks;
			TRACE02(SQL_ATTR_USE_BOOKMARKS,value);
		    break;

		case SQL_ATTR_CURSOR_SENSITIVITY:
			value = cursorSensitivity;
			TRACE02(SQL_ATTR_CURSOR_SENSITIVITY,value);
		    break;

		case SQL_ATTR_ENABLE_AUTO_IPD:		// 15 
			value = enableAutoIPD;
			TRACE02(SQL_ATTR_ENABLE_AUTO_IPD,value);
		    break;

		case SQL_ATTR_PARAMSET_SIZE:		// 22
			value = applicationParamDescriptor->headArraySize;
			TRACE02(SQL_ATTR_PARAMSET_SIZE,value);
			break;

		case SQL_ATTR_FETCH_BOOKMARK_PTR:		//	16
			value = (intptr_t)fetchBookmarkPtr;
			TRACE02(SQL_ATTR_FETCH_BOOKMARK_PTR,value);
		    break;

		case SQL_ATTR_NOSCAN:					// 2
			value = noscanSQL;
			TRACE02(SQL_ATTR_NOSCAN,value);
		    break;

		default:
			return sqlReturn (SQL_ERROR, "HYC00", "Optional feature not implemented");
		}

		if (string)
			return returnStringInfo (ptr, bufferLength, lengthPtr, string);

		if (ptr)
			*(intptr_t*) ptr = value;

		if (lengthPtr)
			*lengthPtr = sizeof (intptr_t);
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlGetCursorName(SQLCHAR *name, int bufferLength, SQLSMALLINT *nameLength)
{
	clearErrors();
	try
	{
		return returnStringInfo (name, bufferLength, nameLength, cursorName);
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	return sqlSuccess();
}

inline
SQLRETURN OdbcStatement::transferDataToBlobParam ( DescRecord *recordApp )
{
	SQLRETURN ret = SQL_SUCCESS;
	recordApp->endBlobDataTransfer();
	CBindColumn &bindCol = (*listBindIn)[ parameterNeedData - 1 ];
	switch (recordApp->conciseType)
	{
	case SQL_C_CHAR:
		ret = convert->convStreamHexStringToBlob(bindCol.appRecord,bindCol.impRecord);
		break;
	case SQL_C_WCHAR:
		ret = convert->convStreamHexStringToBlob(bindCol.appRecord,bindCol.impRecord);
		break;
	case SQL_C_BINARY:
		ret = convert->convStreamToBlob(bindCol.appRecord,bindCol.impRecord);
		break;
	}
	return ret;
}

void OdbcStatement::bindInputOutputParam(int param, DescRecord * recordApp)
{
	OdbcDesc * ipd = implementationParamDescriptor;
	StatementMetaData * metaDataIn = ipd->metaDataIn;
	StatementMetaData * metaDataOut = ipd->metaDataOut;

	if ( !metaDataOut && !metaDataIn )
		return;

	DescRecord *record = ipd->getDescRecord ( param );
	const int inputs = metaDataIn->getColumnCount();

	// From here on inputs are 1..inputs and outputs follow
	if ( ipd->isReturnValueFirst && param <= inputs + 1 )
		param = param == 1 ? inputs + 1 : param - 1;

	if ( isOutputType( record->parameterType ) && param <= inputs )
		throw std::runtime_error( "An input value of the statement is bound as an output parameter" );

	if ( param <= inputs )
	{
		if ( !record->isDefined )
		{
			// A string transfer leaves sqldata pointing at the application's buffer.
			// Take the parameter's own buffer back before describing it again, or
			// the next converter writes into memory that is not the driver's.
			if ( record->headSqlVarPtr )
				record->headSqlVarPtr->restoreOrgPtrSqlData();

			ipd->defFromMetaDataIn( param, record );
		}
		
		if( recordApp->conciseType == SQL_C_DEFAULT )
		{
			record->setDefault ( recordApp );
			recordApp->conciseType = ipd->getDefaultFromSQLToConciseType ( record->type );
		}

		recordApp->fnConv = convert->getAdressFunction( recordApp, record );

		switch ( recordApp->conciseType )
		{
		case SQL_C_CHAR:
		case SQL_C_WCHAR:
		case SQL_C_BINARY:
			break;

		default:	// BufferLength is ignored for fixed-length C types
			recordApp->sizeColumnExtendedFetch = ipd->getConciseSize( recordApp->conciseType, recordApp->length );
		}

//		if ( convert->isIdentity() )
			addBindParam ( param, record, recordApp );
	}
	else if ( param -= inputs, param <= metaDataOut->getColumnCount() )
	{
		ipd->defFromMetaDataOut( param, record );

		if( recordApp->conciseType == SQL_C_DEFAULT )
		{
			record->setDefault ( recordApp );
			recordApp->conciseType = ipd->getDefaultFromSQLToConciseType(record->type);
		}

		switch ( recordApp->conciseType )
		{
		case SQL_C_CHAR:
		case SQL_C_WCHAR:
		case SQL_C_BINARY:
			break;

		default:	// BufferLength is ignored for fixed-length C types
			recordApp->sizeColumnExtendedFetch = ipd->getConciseSize( recordApp->conciseType, recordApp->length );
		}

		record->fnConv = convert->getAdressFunction(record, recordApp);

//		if ( convert->isIdentity() )
			addBindColumn ( param, record, recordApp );
	}
	else
		return;

	record->isPrepared = true;
	recordApp->isPrepared = true;
}

void OdbcStatement::bindOutputColumn(int column, DescRecord * recordApp)
{
	if ( !implementationRowDescriptor->metaDataOut )
		return;
	
	OdbcDesc * ird = implementationRowDescriptor;
	DescRecord *record = ird->getDescRecord ( column );

	if( !column )
	{
		recordApp->setDefault ( record );
		recordApp->isZeroColumn = true;
		record->isZeroColumn = true;
	}
	else
	{
		if ( !record->isDefined )
			ird->defFromMetaDataOut ( column, record );
		
		if( recordApp->conciseType == SQL_C_DEFAULT )
		{
			record->setDefault ( recordApp );
			recordApp->conciseType = ird->getDefaultFromSQLToConciseType(record->type);
		}
	}

	record->fnConv = convert->getAdressFunction( record, recordApp );

	switch ( recordApp->conciseType )
	{
	case SQL_C_CHAR:
	case SQL_C_WCHAR:
	case SQL_C_BINARY:
		if ( recordApp->sizeColumnExtendedFetch )
			break;

		// NS: if buffer is the NULL pointer, that is, if BindCol was used to 
		// unbind the buffer, do not care about passed zero buffer length. This
		// is the violation of SQL/CLI spec, but seems harmless and is necessary
		// to support Firebird as the back-end for MS Project 2003 
		if ( !recordApp->dataPtr )
			break;

		postError( "HY090", "Invalid string or buffer length" );

	default:
		recordApp->sizeColumnExtendedFetch = ird->getConciseSize( recordApp->conciseType, recordApp->length );
	}

//	if ( convert->isIdentity() )
		addBindColumn ( column, record, recordApp );

	record->isPrepared = true;
	recordApp->isPrepared = true;
}

bool OdbcStatement::registerOutParameter()
{
	registrationOutParameter = true;

	int param = implementationParamDescriptor->metaDataIn->getColumnCount();

	if ( !(param + numberColumns) )
		return true;

	int nCountApp = applicationParamDescriptor->headCount;

	if ( nCountApp >= ++param + numberColumns )
	{
		postError ("07002", "COUNT field incorrect");
		return false;
	}

	const bool isReturnValueFirst = implementationParamDescriptor->isReturnValueFirst;
	isRegistrationOutParameter = isReturnValueFirst || param <= nCountApp;

	if ( isReturnValueFirst )
	{
		DescRecord * recordApp = applicationParamDescriptor->getDescRecord ( 1 );
		if ( !recordApp->isPrepared && recordApp->isDefined )
			bindInputOutputParam ( 1, recordApp );
		++param;
	}

	for ( ; param <= nCountApp; ++param)
	{
		DescRecord * recordApp = applicationParamDescriptor->getDescRecord ( param );
		if ( !recordApp->isPrepared && recordApp->isDefined )
			bindInputOutputParam ( param, recordApp );
	}

	if ( !implementationParamDescriptor->headCount ) // count input param
		convert->setBindOffsetPtrFrom ( applicationParamDescriptor->headBindOffsetPtr, applicationParamDescriptor->headBindOffsetPtr );

	return true;
}

// Each set of an array has its own indicators.
void OdbcStatement::setDataAtExec( bool arrayColumnWiseBinding )
{
	int nInputParam = statement->getStatementMetaDataIPD()->getColumnCount();
	SQLLEN bindOffset = arrayColumnWiseBinding ? bindOffsetIndColumnWiseBinding
											   : *applicationParamDescriptor->headBindOffsetPtr;

	for ( int n = 1; n <= nInputParam; ++n )
	{
		DescRecord *record = getInputRecord ( n );
		SQLLEN *length = record->indicatorPtr ? (SQLLEN*)((char*)record->indicatorPtr + bindOffset) : NULL;

		record->data_at_exec = length &&
			(*length == SQL_DATA_AT_EXEC || *length <= SQL_LEN_DATA_AT_EXEC_OFFSET);
		record->startedTransfer = false;
		record->dataOffset = 0;
	}
}

// What SQLParamData returns for a parameter: its bound address in the current set.
//	Bound Address + Binding Offset + ((Row Number - 1) x Element Size)
SQLPOINTER OdbcStatement::getParamAddress( DescRecord * record )
{
	OdbcDesc *apd = applicationParamDescriptor;
	uintptr_t address = (uintptr_t)record->dataPtr;

	if ( apd->headBindOffsetPtr )
		address += *apd->headBindOffsetPtr;

	if ( needDataParamArray )
		address += (SQLLEN)rowNumberParamArray * ( apd->headBindType == SQL_PARAM_BIND_BY_COLUMN
													? (SQLLEN)record->sizeColumnExtendedFetch : (SQLLEN)apd->headBindType );
	return (SQLPOINTER)address;
}

SQLRETURN OdbcStatement::inputParam( bool arrayColumnWiseBinding, bool newParamSet )
{
	SQLRETURN retCode, ret = SQL_SUCCESS;
	StatementMetaData *metaData = statement->getStatementMetaDataIPD();
	int nInputParam = metaData->getColumnCount();

	waitingForData = false;

	if( nInputParam )
	{
		if(parameterNeedData == 0)
		{
			if ( !implementationParamDescriptor->isDefined() )
				implementationParamDescriptor->setDefined(true);

			rebindParam( true );

			if ( listBindIn->GetCount() < nInputParam )
			{
				postError ("07002", "COUNT field incorrect");
				return SQL_ERROR;
			}

			parameterNeedData = 1;
			convert->setBindOffsetPtrFrom ( applicationParamDescriptor->headBindOffsetPtr, applicationParamDescriptor->headBindOffsetPtr );
			convert->setBindOffsetPtrTo(NULL, NULL);
		}

		if ( newParamSet )
			setDataAtExec( arrayColumnWiseBinding );

		for (int n = parameterNeedData; n <= nInputParam; ++n)
		{
			DescRecord *record = getInputRecord (n);

			if ( arrayColumnWiseBinding )
			{
				// the bind offset is in bytes, only the row number counts elements
				bindOffsetColumnWiseBinding = *applicationParamDescriptor->headBindOffsetPtr
												+ (SQLLEN)rowNumberParamArray * record->sizeColumnExtendedFetch;

				convert->setBindOffsetPtrFrom ( &bindOffsetColumnWiseBinding, 
												&bindOffsetIndColumnWiseBinding );
			}

			if ( record->data_at_exec )
			{
				parameterNeedData = n;
				
				if ( record->startedTransfer )
				{
					if ( record->isBlobOrArray )
						transferDataToBlobParam ( record );
					else
					{
						record->startedTransfer = false;
						record->dataOffset = 0;
					}
					continue;
				}

				record->isBlobOrArray = metaData->isBlobOrArray ( parameterNeedData );

				if ( record->isBlobOrArray )
				{
					switch (record->conciseType)
					{
					case SQL_C_CHAR:
					case SQL_C_WCHAR:
					case SQL_C_BINARY:
						if ( !record->dataBlobPtr )
							metaData->createBlobDataTransfer ( parameterNeedData, record->dataBlobPtr );
					}
				}

				waitingForData = true;
				return SQL_NEED_DATA;
			}
			else if ( isStreamedParam( n + implementationParamDescriptor->isReturnValueFirst )
					 && !( record->indicatorPtr && *record->indicatorPtr == SQL_NULL_DATA ) )
			{
				parameterNeedData = 0;
				return sqlReturn( SQL_ERROR, "HY090", "Invalid string or buffer length: a streamed parameter gets its value at execution" );
			}
			else if( record->dataPtr || 
					 (record->indicatorPtr && *record->indicatorPtr == SQL_NULL_DATA) )
			{
				CBindColumn &bindCol = (*listBindIn)[n-1];
				retCode = (convert->*bindCol.appRecord->fnConv)(bindCol.appRecord,bindCol.impRecord);
				if ( retCode != SQL_SUCCESS )
				{
					ret = retCode;
					if ( ret != SQL_SUCCESS_WITH_INFO )
						break;
				}
			}
		}
	}

	return ret;
}

SQLRETURN OdbcStatement::executeStatement()
{
	if ( needDataParamArray && parameterNeedData )	// SQLParamData continues an array
		return executeStatementParamArray();

	SQLRETURN ret;

	if ( (ret = inputParam(), ret) && ret != SQL_SUCCESS_WITH_INFO )
		return ret;

	statement->executeStatement();
	sqlDiagRowCount = statement->getUpdateCount();	// -1 for a query

	if ( statement->isActiveSelectForUpdate() || setPreCursorName )
		statement->setCursorName(cursorName);

	if ( statement->getMoreResults() )
		setResultSet (statement->getResultSet(), false);

	if ( statement->isActiveSelect() && isStaticCursor() )
	{
		resultSet->readStaticCursor(); 
		setCursorRowCount(limitRowCount(resultSet->getCountRowsStaticCursor()));
	}
	else if ( statement->isActiveModify() && statement->getUpdateCount() <= 0 )
	{
		if ( connection->env->useAppOdbcVersion == SQL_OV_ODBC3 )
			return SQL_NO_DATA;
		else
		{
			postError( "01S03", "No rows updated or deleted" );
			return SQL_SUCCESS_WITH_INFO;
		}
	}

	return SQL_SUCCESS;
}

SQLRETURN OdbcStatement::executeStatementParamArray()
{
	SQLRETURN ret = SQL_SUCCESS;
	SQLULEN rowCount = 0;
	SQLULEN *rowCountPt = implementationParamDescriptor->headRowsProcessedPtr ? implementationParamDescriptor->headRowsProcessedPtr
							: &rowCount;
	SQLUSMALLINT *statusPtr = implementationParamDescriptor->headArrayStatusPtr ? implementationParamDescriptor->headArrayStatusPtr
								: NULL;
	SQLUSMALLINT *operationPtr = applicationParamDescriptor->headArrayStatusPtr;
	int rowSize = applicationParamDescriptor->headBindType;
	int nCountRow = applicationParamDescriptor->headArraySize;
	SQLLEN	*&headBindOffsetPtr = applicationParamDescriptor->headBindOffsetPtr;
	SQLLEN	*bindOffsetPtrSave = headBindOffsetPtr;
	SQLLEN	bindOffsetPtrTmp = headBindOffsetPtr ? *headBindOffsetPtr : 0;
	bool arrayColumnWiseBinding = rowSize == SQL_PARAM_BIND_BY_COLUMN;
	bool resume = needDataParamArray && parameterNeedData;	// the data of the current set has arrived
	bool isProcedureArray = isProcedure();

	if ( !resume && hasStreamedParam() )
		return sqlReturn( SQL_ERROR, "HYC00", "Streamed parameters are not supported with arrays of parameters" );

	// Every way out: the array is finished, unless it waits for data
	auto restoreBindOffset = [&]( bool needData = false )
	{
		needDataParamArray = needData;
		if ( !needData )
			parameterNeedData = 0;
		headBindOffsetPtr = bindOffsetPtrSave;
		convert->setBindOffsetPtrFrom ( applicationParamDescriptor->headBindOffsetPtr, applicationParamDescriptor->headBindOffsetPtr );
	};

	// The sets of an INSERT, UPDATE or DELETE are collected and executed together.
	// The results are those of an execution set by set. In autocommit mode the
	// sets are committed at the end, or when one fails.
	struct CollectedSet
	{
		int			row;
		SQLULEN		processed;
		SQLUSMALLINT status;
	};
	std::vector<CollectedSet> collected;
	bool useBatch = !resume && !isProcedureArray && nCountRow > 1 && statement->canBatch();
	bool isBatchCommitted = true;
	bool isBatchError = false;		// the status of the sets is already right

	auto commitBatch = [&]()
	{
		if ( isBatchCommitted )
			return;
		isBatchCommitted = true;

		try
		{
			statement->commitAutoProcedure();
		}
		catch ( ... )
		{
			// Everything since the last commit is lost
			isBatchError = true;
			restoreBindOffset();
			updateCountParamArray = 0;
			sqlDiagRowCount = 0;
			if ( statusPtr )
				for ( int n = 0; n < nCountRow; ++n )
					if ( statusPtr[n] == SQL_PARAM_SUCCESS || statusPtr[n] == SQL_PARAM_SUCCESS_WITH_INFO )
						statusPtr[n] = SQL_PARAM_ERROR;
			throw;
		}
	};

	auto executeBatch = [&]()
	{
		if ( collected.empty() )
			return;

		std::vector<CollectedSet> sets;
		sets.swap( collected );
		isBatchCommitted = false;

		auto report = [&]()
		{
			const std::vector<int>& counts = statement->getBatchCounts();
			for ( size_t n = 0; n < counts.size(); ++n )
			{
				if ( counts[n] > 0 )
					updateCountParamArray += counts[n];
				if ( statusPtr )
					statusPtr[sets[n].row] = sets[n].status;
			}
			sqlDiagRowCount = updateCountParamArray;
			return counts.size();
		};

		try
		{
			statement->executeBatch();
		}
		catch ( ... )
		{
			isBatchError = true;
			restoreBindOffset();
			const size_t failed = report();
			statement->clearBatch();
			if ( failed < sets.size() )
			{
				*rowCountPt = sets[failed].processed;
				if ( statusPtr )
					statusPtr[sets[failed].row] = SQL_PARAM_ERROR;
			}
			commitBatch();		// the sets before it
			throw;
		}

		report();
	};

	if ( useBatch )
		statement->clearBatch();

	headBindOffsetPtr = &bindOffsetPtrTmp;
	needDataParamArray = false;
	bool isProcedureSetDone = false;

	if ( resume )
	{
		bindOffsetPtrTmp += (SQLLEN)rowNumberParamArray * rowSize;
		convert->setBindOffsetPtrFrom ( headBindOffsetPtr, headBindOffsetPtr );
	}
	else
	{
		*rowCountPt = rowNumberParamArray = 0;
		updateCountParamArray = 0;

		if ( statusPtr )
			for ( int n = 0; n < nCountRow; ++n )
				statusPtr[n] = SQL_PARAM_UNUSED;
	}

	// SQLParamData has cleared the field: count the sets done before it, too
	sqlDiagRowCount = updateCountParamArray;

	while ( rowNumberParamArray < nCountRow )
	{
		if ( !resume && operationPtr && operationPtr[rowNumberParamArray] == SQL_PARAM_IGNORE )
		{
			bindOffsetPtrTmp += rowSize;
			++rowNumberParamArray;
			continue;
		}

		if ( arrayColumnWiseBinding )
			bindOffsetIndColumnWiseBinding = bindOffsetPtrTmp + (SQLLEN)rowNumberParamArray * sizeof ( SQLLEN );

		try
		{
			bool newParamSet = !resume;
			resume = false;

			if ( newParamSet )
				++*rowCountPt;

			if ( isProcedureSetDone )	// its output values are given up, commit it now
				statement->commitAutoProcedure();
			isProcedureSetDone = false;

			if ( (ret = inputParam( arrayColumnWiseBinding, newParamSet ), ret) && ret != SQL_SUCCESS_WITH_INFO )
			{
				try
				{
					executeBatch();
					commitBatch();
				}
				catch ( ... )
				{
					// An earlier set failed, so this one was not reached
					const SQLLEN rowCountBefore = sqlDiagRowCount;
					clearErrors();
					sqlDiagRowCount = rowCountBefore;
					throw;
				}
				useBatch = false;
				restoreBindOffset( ret == SQL_NEED_DATA );
				if ( ret == SQL_NEED_DATA )
					return ret;		// SQLParamData comes back for this set
				if ( statusPtr )
					statusPtr[rowNumberParamArray] = SQL_PARAM_ERROR;
				return ret;
			}

			if ( useBatch )
			{
				bool isAdded = statement->addBatchSet();
				if ( !isAdded )
				{
					executeBatch();
					isAdded = statement->addBatchSet();
				}

				if ( isAdded )
				{
					const SQLUSMALLINT status = ret == SQL_SUCCESS_WITH_INFO ? SQL_PARAM_SUCCESS_WITH_INFO : SQL_PARAM_SUCCESS;
					collected.push_back( { rowNumberParamArray, *rowCountPt, status } );
					bindOffsetPtrTmp += rowSize;
					parameterNeedData = 1;
					++rowNumberParamArray;
					continue;
				}

				commitBatch();	// this set is executed alone
			}

			if ( !isProcedureArray )
				statement->executeStatement();
			else if ( (ret = executeProcedureParamSet( ret, arrayColumnWiseBinding ), ret) && ret != SQL_SUCCESS_WITH_INFO )
			{
				restoreBindOffset();
				if ( statusPtr )
					statusPtr[rowNumberParamArray] = SQL_PARAM_ERROR;
				return ret;
			}
		}
		catch ( ... )
		{
			if ( !isBatchError )
			{
				executeBatch();		// the values of this set could not be converted
				commitBatch();
				restoreBindOffset();
				if ( statusPtr )
					statusPtr[rowNumberParamArray] = SQL_PARAM_ERROR;
			}
			throw;
		}

		isProcedureSetDone = isProcedureArray;
		const int updateCount = statement->getUpdateCount();
		updateCountParamArray += updateCount;
		sqlDiagRowCount = updateCount >= 0 ? updateCountParamArray : -1;	// -1: not known, as in SQLRowCount

		if ( statusPtr )
			statusPtr[rowNumberParamArray] = ret == SQL_SUCCESS_WITH_INFO ? SQL_PARAM_SUCCESS_WITH_INFO : SQL_PARAM_SUCCESS;

		bindOffsetPtrTmp += rowSize;
		parameterNeedData = 1;
		++rowNumberParamArray;
	}

	executeBatch();
	commitBatch();
	restoreBindOffset();

	if ( isProcedureArray )
		setProcedureResultSet();	// the one of the last set
	else if ( statement->getMoreResults() )
		setResultSet (statement->getResultSet(), false);

	return ret;
}

SQLRETURN OdbcStatement::executeProcedure()
{
	if ( applicationParamDescriptor->headArraySize > 1 )
		return executeStatementParamArray();

	SQLRETURN ret;

	if ( (ret = inputParam(), ret) && ret != SQL_SUCCESS_WITH_INFO )
		return ret;

	if ( (ret = executeProcedureParamSet( ret ), ret) && ret != SQL_SUCCESS_WITH_INFO )
		return ret;

	sqlDiagRowCount = statement->getUpdateCount();
	if ( outputStreamed )
		return SQL_PARAM_DATA_AVAILABLE;
	setProcedureResultSet();
	return ret;
}

// The output values are a result set unless the application bound them.
void OdbcStatement::setProcedureResultSet()
{
	if ( isRegistrationOutParameter || !numberColumns )
		return;

	releaseResultSet();

	if ( statement->getMoreResults() )
	{
		setResultSet (statement->getResultSet(), false);
		execute = &OdbcStatement::executeProcedure;
		fetchNext = &ResultSet::nextFromProcedure;
	}
}

// Runs the procedure with the input values already converted and returns the
// values of the bound output parameters. ret is the result of inputParam().
SQLRETURN OdbcStatement::executeProcedureParamSet( SQLRETURN ret, bool arrayColumnWiseBinding )
{
	if ( !registrationOutParameter )
		if ( !registerOutParameter() )
			return SQL_ERROR;

	bool hasOutput = statement->executeProcedure();

	if ( hasOutput )
	{
		if ( isRegistrationOutParameter )
		{
			SQLRETURN retCode;

			++countFetched;
			convert->statusReturnData = true;

			// The bind offset applies to the application's buffers, not to the driver's
			SQLLEN * bindOffsetPtr = applicationParamDescriptor->headBindOffsetPtr;
			convert->setBindOffsetPtrFrom ( NULL, NULL );
			convert->setBindOffsetPtrTo ( bindOffsetPtr, bindOffsetPtr );

			CBindColumn * bindParam = listBindOut->GetHeadPosition();
			while( bindParam )
			{
				if ( isStreamedParamType( bindParam->impRecord->parameterType ) )
				{
					bindParam = listBindOut->GetNext();
					continue;
				}

				if ( arrayColumnWiseBinding )
				{
					bindOffsetColumnWiseBinding = *bindOffsetPtr
								+ (SQLLEN)rowNumberParamArray * bindParam->appRecord->sizeColumnExtendedFetch;
					convert->setBindOffsetPtrTo ( &bindOffsetColumnWiseBinding, &bindOffsetIndColumnWiseBinding );
				}

				bindParam->impRecord->currentFetched = 0;	// a new value, not the rest of the last BLOB
				retCode = (convert->*bindParam->impRecord->fnConv)(bindParam->impRecord,bindParam->appRecord);
				if ( retCode != SQL_SUCCESS )
				{
					ret = retCode;
					if ( ret != SQL_SUCCESS_WITH_INFO )
						break;
				}
				bindParam = listBindOut->GetNext();
			}
			convert->statusReturnData = false;
			convert->setBindOffsetPtrFrom ( bindOffsetPtr, bindOffsetPtr );
			convert->setBindOffsetPtrTo ( NULL, NULL );
		}
	}

	// Autocommit: the call is complete, unless a result set follows
	if ( ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO )
		statement->rollbackAutoProcedure();
	else if ( !hasOutput || isRegistrationOutParameter )
	{
		if ( hasOutput )
			beginOutputStream();
		if ( !outputStreamed )
			statement->commitAutoProcedure();
	}

	return ret;
}

SQLRETURN OdbcStatement::executeCommit()
{
	if ( bulkInsert )
		bulkInsert->statement->commitLocal();

	if ( statement->isActiveLocalTransaction() )
	{
		try
		{
			statement->commitLocal();
			return SQL_SUCCESS;
		}
		catch (const SQLException &ex)
		{
			postError( "S1000", ex );
			return SQL_ERROR;
		}
		catch (const std::exception &ex)
		{
			postError( "S1000", ex );
			return SQL_ERROR;
		}
	}
	return connection->sqlEndTran( SQL_COMMIT );
}
	
SQLRETURN OdbcStatement::executeRollback()
{
	if ( bulkInsert )
		bulkInsert->statement->rollbackLocal();

	if ( statement->isActiveLocalTransaction() )
	{
		try
		{
			statement->rollbackLocal();
			return SQL_SUCCESS;
		}
		catch (const SQLException &ex)
		{
			postError( "S1000", ex );
			return SQL_ERROR;
		}
		catch (const std::exception &ex)
		{
			postError( "S1000", ex );
			return SQL_ERROR;
		}
	}
	return connection->sqlEndTran( SQL_ROLLBACK );
}

// UPDATE and DELETE ... WHERE CURRENT OF change the row that the server has sent last. If
// SQLSetPos has moved the cursor to another row of the rowset, that would be the wrong one.
bool OdbcStatement::changesOtherRow()
{
	auto word = []( const char *text, const char *expected )
	{
		const size_t length = strlen( expected );
		const unsigned char after = strncasecmp( text, expected, length ) ? 'x' : text[length];
		return isalnum( after ) || after == '_' || after == '$' ? (const char*)NULL : text + length;
	};
	auto skipSpace = []( const char *text )
	{
		while ( isspace( (unsigned char)*text ) )
			++text;
		return text;
	};

	for ( OdbcStatement *other = connection->statements; other; other = (OdbcStatement*)other->next )
	{
		if ( !other->forwardRow )
			continue;

		for ( const char *text = sqlPrepareString; *text; ++text )
		{
			const char *next = word( text, "CURRENT" );
			if ( next )
				next = word( skipSpace( next ), "OF" );
			if ( !next )
				continue;
			next = skipSpace( next );
			if ( word( *next == '"' ? next + 1 : next, other->cursorName ) )
				return true;
		}
	}
	return false;
}

// Runs a statement that takes one set of parameters and reports that set in
// SQL_ATTR_PARAMS_PROCESSED_PTR and SQL_ATTR_PARAM_STATUS_PTR.
SQLRETURN OdbcStatement::executeParamSet()
{
	if ( changesOtherRow() )
		return sqlReturn( SQL_ERROR, "HY109", "Invalid cursor position: only the row that was fetched last can be changed" );

	// an array of sets does its own reporting; a query runs with the first set only
	if ( execute == &OdbcStatement::executeStatementParamArray
		|| ( applicationParamDescriptor->headArraySize > 1
			&& ( statement->isActiveModify() || isProcedure() ) ) )
		return (this->*execute)();

	SQLULEN *processedPtr = implementationParamDescriptor->headRowsProcessedPtr;
	SQLUSMALLINT *statusPtr = implementationParamDescriptor->headArrayStatusPtr;

	if ( processedPtr )
		*processedPtr = 0;

	if ( statusPtr )
		for ( SQLUINTEGER n = 0; n < applicationParamDescriptor->headArraySize; ++n )
			statusPtr[n] = SQL_PARAM_UNUSED;

	auto report = [&]( SQLUSMALLINT status )
	{
		if ( processedPtr )
			*processedPtr = 1;
		if ( statusPtr )
			*statusPtr = status;
	};

	SQLRETURN ret;

	try
	{
		ret = (this->*execute)();
	}
	catch ( ... )
	{
		report( SQL_PARAM_ERROR );
		throw;
	}

	switch ( ret )
	{
	case SQL_NEED_DATA:
		break;	// not processed yet, SQLParamData comes back here
	case SQL_SUCCESS:
	case SQL_NO_DATA:
	case SQL_PARAM_DATA_AVAILABLE:
		report( SQL_PARAM_SUCCESS );
		break;
	case SQL_SUCCESS_WITH_INFO:
		report( SQL_PARAM_SUCCESS_WITH_INFO );
		break;
	default:
		report( SQL_PARAM_ERROR );
	}

	return ret;
}

SQLRETURN OdbcStatement::executeNone()
{
	return sqlSuccess();
}

SQLRETURN OdbcStatement::executeCreateDatabase()
{
	connection->connection->sqlExecuteCreateDatabase( sqlPrepareString );
	return SQL_SUCCESS;
}

SQLRETURN OdbcStatement::sqlGetTypeInfo(int dataType)
{
	clearErrors();
	releaseStatement();

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		// Programs of ODBC 3.8 can handle types that ODBC doesn't have. Others might take the last
		// name of a type instead of the first, and create INT128 columns for text.
		setResultSet (metaData->getTypeInfo (dataType, connection->env->odbcVersion == 380), false);
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlParamData(SQLPOINTER *ptr)
{	
	ServerCall call( this );
	SQLRETURN retcode = sqlSuccess();

	clearErrors();

	if ( outputStreamed )
	{
		if ( ++currentStream < (int)streamedParams.size() )
		{
			*ptr = getParamAddress( applicationParamDescriptor->getDescRecord( streamedParams[currentStream].param ) );
			return SQL_PARAM_DATA_AVAILABLE;
		}

		try
		{
			endOutputStream();
		}
		catch ( const SQLException& ex )
		{
			postError( "HY000", ex );
			return SQL_ERROR;
		}
		catch ( const std::exception& ex )
		{
			postError( "HY000", ex );
			return SQL_ERROR;
		}
		return sqlSuccess();
	}

	if (parameterNeedData == 0)
		return sqlReturn (SQL_ERROR, "HY010", "Function sequence error :: OdbcStatement::sqlParamData");

    if (parameterNeedData-1 > implementationParamDescriptor->headCount)
		return sqlReturn (SQL_ERROR, "HY000", "General error :: OdbcStatement::sqlParamData");

	DescRecord *binding = getInputRecord ( parameterNeedData );

	*ptr = getParamAddress( binding );

	if( binding->indicatorPtr && binding->data_at_exec )
	{
		if ( binding->startedTransfer )
		{
			// The other half of the last character never came
			if ( binding->highSurrogate )
				return abandonNeedData( binding, convert->postCharacterError() );

			// continue into (this->*execute)();
		}
		else
		{
			StatementMetaData *metaData = statement->getStatementMetaDataIPD();

			if( metaData )
			{
				binding->isBlobOrArray = metaData->isBlobOrArray(parameterNeedData);

				if ( binding->isBlobOrArray )
				{
					switch (binding->conciseType)
					{
					case SQL_C_CHAR:
					case SQL_C_WCHAR:
					case SQL_C_BINARY:
						if ( !binding->dataBlobPtr )
						{
							binding->startedTransfer = false;
							metaData->createBlobDataTransfer ( parameterNeedData, binding->dataBlobPtr );
						}
						if ( !binding->startedTransfer )
							binding->beginBlobDataTransfer();
					}
				}
			}

			return SQL_NEED_DATA;
		}
	}
	
	try
	{

		retcode = executeParamSet();
		
		if ( retcode == SQL_NEED_DATA )
			*ptr = getParamAddress( getInputRecord ( parameterNeedData ) );
		else if ( retcode == SQL_PARAM_DATA_AVAILABLE )
			*ptr = getParamAddress( applicationParamDescriptor->getDescRecord( streamedParams[0].param ) );

		if ( SQL_SUCCEEDED( retcode ) || retcode == SQL_PARAM_DATA_AVAILABLE )
			setDynamicFunction();
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		retcode = SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		retcode = SQL_ERROR;
	}

	if (retcode && retcode != SQL_SUCCESS_WITH_INFO)
		return retcode;

	return sqlSuccess();
}

// Only these C types are passed to a BLOB in pieces; any other value is
// converted by the SQLPutData call that supplies it.
static bool isStreamedType( int conciseType )
{
	return conciseType == SQL_C_CHAR || conciseType == SQL_C_WCHAR || conciseType == SQL_C_BINARY;
}

// The value was not taken over: give up this execution
SQLRETURN OdbcStatement::abandonNeedData( DescRecord * binding, SQLRETURN ret )
{
	binding->startedTransfer = false;
	binding->dataOffset = 0;
	binding->highSurrogate = 0;
	binding->hasHalfUnit = false;
	parameterNeedData = 0;
	waitingForData = false;
	if ( needDataParamArray && implementationParamDescriptor->headArrayStatusPtr )
		implementationParamDescriptor->headArrayStatusPtr[rowNumberParamArray] = SQL_PARAM_ERROR;
	needDataParamArray = false;
	return ret;
}

SQLRETURN OdbcStatement::sqlPutData (SQLPOINTER value, SQLLEN valueSize)
{
	ServerCall call( this );
	clearErrors();

	if (parameterNeedData == 0)
		return sqlReturn (SQL_ERROR, "HY010", "Function sequence error :: OdbcStatement::sqlPutData");

    if (parameterNeedData > implementationParamDescriptor->headCount)
		return sqlReturn (SQL_ERROR, "HY000", "General error :: OdbcStatement::sqlPutData");

	DescRecord *binding = getInputRecord (parameterNeedData);
	const bool hasLength = isStreamedType( binding->conciseType );

	if ( !value && valueSize != SQL_NULL_DATA && ( valueSize || !hasLength ) )
		return abandonNeedData( binding, sqlReturn( SQL_ERROR, "HY009", "Invalid use of null pointer" ) );
	if ( hasLength && valueSize < 0 && valueSize != SQL_NTS && valueSize != SQL_NULL_DATA )
		return abandonNeedData( binding, sqlReturn( SQL_ERROR, "HY090", "Invalid string or buffer length" ) );

	try
	{
		return putData( binding, value, valueSize );
	}
	catch ( const SQLException &ex )
	{
		postError( "HY000", ex );
	}
	catch ( const std::exception &ex )
	{
		postError( "HY000", ex );
	}
	return abandonNeedData( binding, SQL_ERROR );	// the statement can be executed again
}

// Takes one piece of a parameter that is sent during execution
SQLRETURN OdbcStatement::putData( DescRecord *binding, SQLPOINTER value, SQLLEN valueSize )
{
	std::vector<char> bytes;

	if ( valueSize != SQL_NULL_DATA && binding->isBlobOrArray && isStreamedType( binding->conciseType ) )
	{
		if ( !binding->startedTransfer )
			binding->beginBlobDataTransfer();

		if ( valueSize == SQL_NTS )
			if ( binding->conciseType == SQL_C_WCHAR )
				valueSize = (SQLLEN)( wideLength( (WideChar*)value ) * sizeof(WideChar) );
			else // if ( binding->conciseType == SQL_C_CHAR )
				valueSize = (SQLINTEGER)strlen( (char*)value );

		if ( binding->conciseType == SQL_C_WCHAR )
			binding->joinBytes( value, valueSize, bytes );

		if( valueSize )
		{
			if ( binding->conciseType == SQL_C_WCHAR )
			{
				CBindColumn &bindParam = (*listBindIn)[ parameterNeedData - 1 ];

				std::vector<WideChar> piece;
				binding->joinPiece( (WideChar*)value, wideLength( (WideChar*)value, valueSize / sizeof(WideChar) ), piece );

				std::vector<char> text( piece.size() * WideCodec::MAX_BYTES_PER_UNIT + 1 );
				bool lossy = false;
				const size_t length = bindParam.impRecord->codec.fromWide( piece.data(), piece.size(),
																text.data(), text.size(), &lossy );
				if ( lossy )
					return abandonNeedData( binding, convert->postCharacterError() );

				if ( length )
					binding->putBlobSegmentData( (int)length, text.data() );
			}
			else
				binding->putBlobSegmentData (valueSize, value);
		}
	}
	else
	{
		if ( !binding->startedTransfer )
		{
			binding->startedTransfer = true;
			binding->highSurrogate = 0;
			binding->hasHalfUnit = false;
		}

		if ( valueSize == SQL_NTS )
			if ( binding->conciseType == SQL_C_WCHAR )
				valueSize = (SQLLEN)( wideLength( (WideChar*)value ) * sizeof(WideChar) );
			else // if ( binding->conciseType == SQL_C_CHAR )
				valueSize = (SQLINTEGER)strlen( (char*)value );

		if ( binding->conciseType == SQL_C_WCHAR )
			binding->joinBytes( value, valueSize, bytes );

		CBindColumn &bindParam = (*listBindIn)[ parameterNeedData - 1 ];

		// Convert from the buffer and length of this call. The application's own
		// length/indicator keeps SQL_DATA_AT_EXEC for the next execution, and the
		// bind offset applies to the bound buffers only.
		SQLPOINTER dataPtrSave = binding->dataPtr;
		SQLLEN *indicatorPtrSave = binding->indicatorPtr;
		SQLLEN *octetLengthPtrSave = binding->octetLengthPtr;

		binding->dataPtr = value;
		binding->indicatorPtr = binding->octetLengthPtr = &valueSize;
		convert->setBindOffsetPtrFrom ( NULL, NULL );

		SQLRETURN ret = (convert->*bindParam.appRecord->fnConv)(bindParam.appRecord,bindParam.impRecord);

		binding->dataPtr = dataPtrSave;
		binding->indicatorPtr = indicatorPtrSave;
		binding->octetLengthPtr = octetLengthPtrSave;
		convert->setBindOffsetPtrFrom ( applicationParamDescriptor->headBindOffsetPtr, applicationParamDescriptor->headBindOffsetPtr );

		if ( ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO )
		{
			return abandonNeedData( binding, ret );
		}

		// NULL for a BLOB is complete, there is no stream to store
		binding->isBlobOrArray = 0;
	}
	return sqlSuccess();
}

inline
SQLRETURN OdbcStatement::returnData()
{
	SQLRETURN retCode, ret = SQL_SUCCESS;
	int count = listBindOut->GetCount();
	convert->statusReturnData = true;

	if ( count )
	{
		CBindColumn * bindCol = listBindOut->GetRoot();

		while( count-- )
		{
			DescRecord *& imp = bindCol->impRecord;

			retCode = (convert->*imp->fnConv)(imp, bindCol->appRecord);
			if ( retCode != SQL_SUCCESS )
			{
				ret = retCode;
				if ( ret != SQL_SUCCESS_WITH_INFO )
					break;
			}

			bindCol++;
		}
	}

	convert->statusReturnData = false;
	return ret;
}

inline
SQLRETURN OdbcStatement::returnDataFromExtendedFetch( int row, SQLLEN bindOffset )
{
	SQLRETURN retCode, ret = SQL_SUCCESS;
	SQLLEN	&bindOffsetPtrTo = convert->getBindOffsetPtrTo();
	int count = listBindOut->GetCount();
	convert->statusReturnData = true;

	if ( count )
	{
		CBindColumn * bindCol = listBindOut->GetRoot();

		while( count-- )
		{
			DescRecord *& imp = bindCol->impRecord;
			DescRecord *& app = bindCol->appRecord;

			bindOffsetPtrTo = bindOffset + app->sizeColumnExtendedFetch * row;
			retCode = (convert->*imp->fnConv)(imp, app);
			if ( retCode != SQL_SUCCESS )
			{
				ret = retCode;
				if ( ret != SQL_SUCCESS_WITH_INFO )
					break;
			}

			bindCol++;
		}
	}

	convert->statusReturnData = false;
	return ret;
}

// The kind of cursor is chosen before the statement is prepared. unixODBC checks this itself.
SQLRETURN OdbcStatement::checkCursorCanChange()
{
	if ( resultSet )
		return sqlReturn( SQL_ERROR, "24000", "Invalid cursor state" );
	if ( preparedByProgram )
		return sqlReturn( SQL_ERROR, "HY011", "Attribute cannot be set now" );
	return SQL_SUCCESS;
}

SQLRETURN OdbcStatement::sqlSetStmtAttr(int attribute, SQLPOINTER ptr, int length)
{
	clearErrors();

	switch ( attribute )
	{
	case SQL_ATTR_CONCURRENCY:
	case SQL_ATTR_CURSOR_TYPE:
	case SQL_ATTR_SIMULATE_CURSOR:
	case SQL_ATTR_USE_BOOKMARKS:
	case SQL_ATTR_CURSOR_SCROLLABLE:
	case SQL_ATTR_CURSOR_SENSITIVITY:
		if ( checkCursorCanChange() != SQL_SUCCESS )
			return SQL_ERROR;
	}

	try
	{
		switch (attribute)
		{
		case SQL_ATTR_QUERY_TIMEOUT:
			{
				const SQLULEN maxTimeout = 100000000;	// three years
				SQLULEN seconds = (SQLULEN) ptr;
				std::lock_guard<std::mutex> lock( callMutex );
				queryTimeout = seconds > maxTimeout ? maxTimeout : seconds;
				TRACE02(SQL_ATTR_QUERY_TIMEOUT,queryTimeout);
				if ( seconds > maxTimeout )
					postError( "01S02", "Option value changed" );
			}
			break;

		case SQL_ATTR_RETRIEVE_DATA:
			fetchRetData = (intptr_t) ptr;
			TRACE02(SQL_ATTR_RETRIEVE_DATA,(intptr_t) ptr);
			break;

		case SQL_ATTR_PARAM_BIND_TYPE:		// 18
			applicationParamDescriptor->headBindType = (intptr_t) ptr;
			TRACE02(SQL_ATTR_PARAM_BIND_TYPE,(intptr_t) ptr);
			break;

		case SQL_ATTR_PARAM_BIND_OFFSET_PTR:// 17
			applicationParamDescriptor->headBindOffsetPtr = (SQLLEN*)ptr;
			TRACE02(SQL_ATTR_PARAM_BIND_OFFSET_PTR,(intptr_t) ptr);
			break;

		case SQL_ATTR_PARAMS_PROCESSED_PTR:	// 21
			implementationParamDescriptor->headRowsProcessedPtr = (SQLULEN*) ptr;
			TRACE02(SQL_ATTR_PARAMS_PROCESSED_PTR,(intptr_t) ptr);
			break;

		case SQL_ATTR_PARAMSET_SIZE:		// 22
			applicationParamDescriptor->headArraySize = (uintptr_t)ptr;
			TRACE02(SQL_ATTR_PARAMSET_SIZE,(intptr_t) ptr);
			break;

		case SQL_ATTR_ROW_BIND_TYPE:		// SQL_BIND_TYPE 5
			applicationRowDescriptor->headBindType = (intptr_t)ptr;
			TRACE02(SQL_ATTR_ROW_BIND_TYPE,(intptr_t) ptr);
			break;

		case SQL_ATTR_ROW_ARRAY_SIZE:		// 27
			applicationRowDescriptor->headArraySize = (intptr_t) ptr;
			TRACE02(SQL_ATTR_ROW_ARRAY_SIZE,(intptr_t) ptr);
			break;

		case SQL_ATTR_KEYSET_SIZE:           // 8
			keysetSize = (uintptr_t) ptr;
			TRACE02(SQL_ATTR_KEYSET_SIZE,(intptr_t) ptr);
		    break;

		case SQL_ROWSET_SIZE:                // 9
			extendedRowsetSize = (uintptr_t) ptr;
			TRACE02(SQL_ROWSET_SIZE,(intptr_t) ptr);
			break;
				
		case SQL_ATTR_ROWS_FETCHED_PTR:		// 26
			implementationRowDescriptor->headRowsProcessedPtr = (SQLULEN*) ptr;
			TRACE02(SQL_ATTR_ROWS_FETCHED_PTR,(intptr_t) ptr);
			break;

		case SQL_ATTR_ROW_BIND_OFFSET_PTR:	// 23
			applicationRowDescriptor->headBindOffsetPtr = (SQLLEN*)ptr;
			TRACE02(SQL_ATTR_ROW_BIND_OFFSET_PTR,(intptr_t) ptr);
			break;

		case SQL_ATTR_ROW_STATUS_PTR:		// 25
			implementationRowDescriptor->headArrayStatusPtr = (SQLUSMALLINT*)ptr;
			TRACE02(SQL_ATTR_ROW_STATUS_PTR,(intptr_t) ptr);
			break;

 		case SQL_ATTR_CONCURRENCY:			// SQL_CONCURRENCY	7
			currency = (intptr_t) ptr;

			if(currency == SQL_CONCUR_READ_ONLY)
				cursorSensitivity = SQL_INSENSITIVE;
			else
				cursorSensitivity = SQL_UNSPECIFIED;

			TRACE02(SQL_ATTR_CONCURRENCY,(intptr_t) ptr);
			break;

		case SQL_ATTR_CURSOR_TYPE:			// SQL_CURSOR_TYPE 6
			cursorType = (intptr_t) ptr;
			if ( cursorType == SQL_CURSOR_DYNAMIC || cursorType == SQL_CURSOR_KEYSET_DRIVEN )
			{
				cursorType = SQL_CURSOR_STATIC;
				postError( "01S02", "Option value changed: a static cursor is used" );
			}
			if ( cursorType == SQL_CURSOR_FORWARD_ONLY )
			{
				cursorScrollable = SQL_NONSCROLLABLE;
			}
			else if ( cursorType == SQL_CURSOR_STATIC )
			{
				cursorScrollable = SQL_SCROLLABLE;
				if(currency != SQL_CONCUR_READ_ONLY)
					cursorSensitivity = SQL_UNSPECIFIED;
				else
					cursorSensitivity = SQL_INSENSITIVE;
			}
			TRACE02(SQL_ATTR_CURSOR_TYPE,(intptr_t) ptr);
			break;

		case SQL_ATTR_CURSOR_SCROLLABLE:
			cursorScrollable = (intptr_t) ptr;

			if( cursorScrollable == SQL_NONSCROLLABLE )
				cursorType = SQL_CURSOR_FORWARD_ONLY;
			else
				cursorType = SQL_CURSOR_STATIC;

			TRACE02(SQL_ATTR_CURSOR_SCROLLABLE,(intptr_t) ptr);
			break;

		case SQL_ATTR_ASYNC_ENABLE:			// 4
			TRACE02(SQL_ATTR_ASYNC_ENABLE,(intptr_t) ptr);
			if ( (intptr_t) ptr != SQL_ASYNC_ENABLE_OFF && (intptr_t) ptr != SQL_ASYNC_ENABLE_ON )
				return sqlReturn( SQL_ERROR, "HY024", "Invalid attribute value" );
			asyncCall.enabled = (intptr_t) ptr == SQL_ASYNC_ENABLE_ON;
			break;

		// The driver manager sets these when the program has set an event or a callback
		case SQL_ATTR_ASYNC_STMT_NOTIFICATION_CALLBACK:
		case SQL_ATTR_ASYNC_STMT_NOTIFICATION_CONTEXT:
			if ( !connection->fullAsync )
				return sqlReturn( SQL_ERROR, "HYC00", "Optional feature not implemented" );
			if ( attribute == SQL_ATTR_ASYNC_STMT_NOTIFICATION_CALLBACK )
				asyncCall.setNotification( (AsyncNotification)ptr );
			else
				asyncCall.setNotificationContext( ptr );
			break;

		case SQL_ATTR_MAX_ROWS:					// SQL_MAX_ROWS 1
			maxRows = (intptr_t) ptr;
			TRACE02(SQL_ATTR_MAX_ROWS,(intptr_t) ptr);
			break;
		
		case SQL_ATTR_MAX_LENGTH:
			if ( length == SQL_IS_POINTER )
				maxLength = *(intptr_t*) ptr;
			else
				maxLength = (intptr_t) ptr;
			TRACE02(SQL_ATTR_MAX_LENGTH, maxLength);
			break;

		case SQL_ATTR_USE_BOOKMARKS:        //    SQL_USE_BOOKMARKS 12
			applicationRowDescriptor->allocBookmarkField();
			useBookmarks = (intptr_t)ptr;
			TRACE02(SQL_ATTR_USE_BOOKMARKS,(intptr_t) ptr);
			break;

		case SQL_ATTR_CURSOR_SENSITIVITY:    // (-2)
			cursorSensitivity = (intptr_t)ptr;
			if ( cursorSensitivity == SQL_INSENSITIVE )
			{
				currency = SQL_CONCUR_READ_ONLY;
				cursorType = SQL_CURSOR_STATIC;
			}
			else if ( cursorSensitivity == SQL_SENSITIVE )
			{
				currency = SQL_CONCUR_ROWVER;
				cursorType = SQL_CURSOR_STATIC;
			}
			else // if ( cursorSensitivity == SQL_UNSPECIFIED )
			{
				currency = SQL_CONCUR_READ_ONLY;
				cursorType = SQL_CURSOR_FORWARD_ONLY;
			}

			TRACE02(SQL_ATTR_CURSOR_SENSITIVITY,(intptr_t) ptr);
		    break;

		case SQL_ATTR_PARAM_OPERATION_PTR:		// 19
			applicationParamDescriptor->headArrayStatusPtr = (SQLUSMALLINT*)ptr;
			TRACE02(SQL_ATTR_PARAM_OPERATION_PTR,(intptr_t) ptr);
		    break;

		case SQL_ATTR_PARAM_STATUS_PTR:			// 20
			implementationParamDescriptor->headArrayStatusPtr = (SQLUSMALLINT*)ptr;
			TRACE02(SQL_ATTR_PARAM_STATUS_PTR,(intptr_t) ptr);
		    break;

		case SQL_ATTR_ROW_OPERATION_PTR:		//	24
			applicationRowDescriptor->headArrayStatusPtr = (SQLUSMALLINT*)ptr;
			TRACE02(SQL_ATTR_ROW_OPERATION_PTR,(intptr_t) ptr);
			break;

		case SQL_ATTR_ENABLE_AUTO_IPD:			// 15 
			enableAutoIPD = (intptr_t) ptr;
			TRACE02(SQL_ATTR_ENABLE_AUTO_IPD,(intptr_t) ptr);
		    break;

		case SQL_ATTR_FETCH_BOOKMARK_PTR:		//	16
			fetchBookmarkPtr = ptr;
			TRACE02(SQL_ATTR_FETCH_BOOKMARK_PTR,(intptr_t) ptr);
		    break;

		case SQL_ATTR_NOSCAN:					// 2
			noscanSQL = (intptr_t) ptr;
			TRACE02(SQL_ATTR_NOSCAN,(intptr_t) ptr);
		    break;

		case SQL_ATTR_APP_ROW_DESC:
			TRACE02(SQL_ATTR_APP_ROW_DESC,(intptr_t) ptr);
			return useDescriptor( applicationRowDescriptor, saveApplicationRowDescriptor, (OdbcDesc*)ptr );

		case SQL_ATTR_APP_PARAM_DESC:
			TRACE02(SQL_ATTR_APP_PARAM_DESC,(intptr_t) ptr);
			return useDescriptor( applicationParamDescriptor, saveApplicationParamDescriptor, (OdbcDesc*)ptr );

		default:
			return sqlReturn (SQL_ERROR, "HYC00", "Optional feature not implemented");
		}
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlRowCount(SQLLEN *rowCount)
{
	clearErrors();

	try
	{
		if ( statement->isActiveDDL() )
			*rowCount = statement->getUpdateCount();
		else if (!statement->isActive() && !resultSet)
			return sqlReturn (SQL_ERROR, "HY010", "Function sequence error");
		else if ( isStaticCursor() )
			*rowCount = sqlDiagCursorRowCount;
		else
		{
			if ( enFetch != NoneFetch )
				*rowCount = rowNumber;
			else if ( statement->isActive() )
				*rowCount = updateCountParamArray >= 0 ? updateCountParamArray : statement->getUpdateCount();
			else 
				*rowCount = -1;
		}
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

#if defined(_WIN64) || !defined(_WIN32)
SQLRETURN OdbcStatement::sqlColAttribute( int column, int fieldId, SQLPOINTER attributePtr, int bufferLength, SQLSMALLINT *strLengthPtr, SQLLEN *numericAttributePtr )
#else
SQLRETURN OdbcStatement::sqlColAttribute( int column, int fieldId, SQLPOINTER attributePtr, int bufferLength, SQLSMALLINT *strLengthPtr, SQLPOINTER numericAttributePtr )
#endif
{
	clearErrors();
	SQLLEN value;
	const char *string = NULL;
	int realSqlType;

	try
	{
		StatementMetaData *metaData = getStatementMetaDataIRD();
		switch (fieldId)
		{
		case SQL_DESC_LABEL:
		case SQL_COLUMN_NAME:
		case SQL_DESC_NAME:
			string = metaData->getColumnLabel (column);
			break;

		case SQL_DESC_BASE_COLUMN_NAME:
			string = metaData->getColumnName (column);
			break;

		case SQL_DESC_UNNAMED:
			value = (metaData->getColumnLabel (column)) ? SQL_NAMED : SQL_UNNAMED;
			break;

		case SQL_DESC_UNSIGNED:
			value = (metaData->isSigned (column)) ? SQL_FALSE : SQL_TRUE;
			break;

		case SQL_DESC_UPDATABLE:
			value = (metaData->isWritable (column)) ? SQL_ATTR_WRITE : SQL_ATTR_READONLY;
			break;

		case SQL_COLUMN_COUNT:
		case SQL_DESC_COUNT:
			if ( statement && statement->isActiveProcedure() )
				value = 0;
			else
				value = metaData->getColumnCount();
			break;

		case SQL_DESC_CONCISE_TYPE:
			value = metaData->getColumnType (column, realSqlType);
			break;

		case SQL_DESC_TYPE:
			value = OdbcDesc::verboseSqlType( metaData->getColumnType (column, realSqlType) );
			break;

		case SQL_DESC_DATETIME_INTERVAL_CODE:
			value = OdbcDesc::datetimeIntervalCodeOf( metaData->getColumnType (column, realSqlType) );
			break;

		case SQL_COLUMN_LENGTH:		// bytes, SQL_DESC_LENGTH is characters
		case SQL_DESC_OCTET_LENGTH:
			value = metaData->getOctetLength (column);
			break;

		case SQL_DESC_LENGTH:
			switch ( metaData->getColumnType (column, realSqlType) )
			{
			case SQL_BINARY:
			case SQL_VARBINARY:
				value = metaData->getPrecision (column);
				break;
			default:
				value = metaData->getColumnDisplaySize (column);
			}
			break;

		case SQL_COLUMN_PRECISION:
		case SQL_DESC_PRECISION:
			value = metaData->getPrecision (column);
			break;

		case SQL_COLUMN_SCALE:
		case SQL_DESC_SCALE:
			value = metaData->getScale (column);
			break;

		case SQL_DESC_DISPLAY_SIZE:
			value = metaData->getColumnDisplaySize (column);
			break;

		case SQL_COLUMN_NULLABLE:
		case SQL_DESC_NULLABLE:
			value = (metaData->isNullable (column)) ? SQL_NULLABLE : SQL_NO_NULLS;
			break;

		case SQL_DESC_FIXED_PREC_SCALE:
			value = (metaData->isCurrency (column)) ? 1 : 0;
			break;

		case SQL_DESC_AUTO_UNIQUE_VALUE: // REVISAR
		    value = (metaData->isAutoIncrement (column)) ? 1 : 0;
		    break;

		case SQL_DESC_CASE_SENSITIVE:
			value = (metaData->isCaseSensitive (column)) ? SQL_TRUE : SQL_FALSE;
			break;

		case SQL_DESC_SEARCHABLE:
			value = (metaData->isSearchable (column)) ? SQL_PRED_SEARCHABLE : SQL_PRED_NONE;
			break;

		case SQL_DESC_TYPE_NAME:
		case SQL_DESC_LOCAL_TYPE_NAME:
			string = metaData->getColumnTypeName (column);               
			break; 

		case SQL_DESC_BASE_TABLE_NAME:
		case SQL_DESC_TABLE_NAME:
			string = metaData->getTableName (column);
			break;

		case SQL_DESC_SCHEMA_NAME:
			string = metaData->getSchemaName (column);
			break;

		case SQL_DESC_CATALOG_NAME:
			string = metaData->getCatalogName (column);
			break;

		case SQL_DESC_NUM_PREC_RADIX:
			value = metaData->getNumPrecRadix (column);
			break;

		case MSSQL_CA_SS_COLUMN_HIDDEN: //	TRUE if the column referenced is part of a hidden primary key (FOR BROWSE)
			value = 0;					
			break;

		case MSSQL_CA_SS_COLUMN_KEY: // TRUE if the column referenced is part of a primary key for the row (FOR BROWSE)
			value = metaData->isColumnPrimaryKey( column );
			break;

		default:
			{
			JString msg;
			msg.Format ("field id (%d) out of range", fieldId);
			return sqlReturn (SQL_ERROR, "HY091", (const char*) msg);
			}
		}
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	if (string)
	{
		if (bufferLength < 0)
			return sqlReturn (SQL_ERROR, "HY090", "Invalid string or buffer length");
		setString (string, (SQLCHAR*) attributePtr, bufferLength, strLengthPtr);
	}
	else if (numericAttributePtr)
	{
		*(SQLLEN*) numericAttributePtr = value;
		if ( strLengthPtr ) *strLengthPtr = sizeof ( SQLLEN );
	}

	return sqlSuccess();
}

SQLRETURN OdbcStatement::sqlMoreResults()
{
	clearErrors();

	if ( outputStreamed )
	{
		// The program doesn't want the rest of the parameters
		SQLRETURN ret = sqlFreeStmt( SQL_CLOSE );
		return SQL_SUCCEEDED( ret ) ? SQL_NO_DATA : ret;
	}

	if (!statement->isActive() || !statement->getMoreResults() || statement->isActiveProcedure() )
		return SQL_NO_DATA;

	return SQL_SUCCESS;
}


SQLRETURN OdbcStatement::sqlSpecialColumns(unsigned short rowId, SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * table, int tableLength, unsigned short scope, unsigned short nullable)
{
	ServerCall call( this );
	clearErrors();
	releaseStatement();
	std::deque<std::string> temp;

	const char *cat = getString (temp, catalog, catLength, NULL);
	const char *scheme = getString (temp, schema, schemaLength, NULL);
	const char *tbl = getString (temp, table, tableLength, NULL);

	try
	{
		DatabaseMetaData *metaData = connection->getMetaData();
		setResultSet (metaData->specialColumns (cat, scheme, tbl, scope, nullable));
		if ( rowId == SQL_ROWVER )
		{
			resultSet->setPosRowInSet(sqlDiagCursorRowCount ? sqlDiagCursorRowCount - 1 : 0);
			eof = true;
		}
	}
	catch (const SQLException &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError ("HY000", ex);
		return SQL_ERROR;
	}

	return sqlSuccess();
}

}; // end namespace OdbcJdbcLibrary
