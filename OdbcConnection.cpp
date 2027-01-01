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
 *	2003-03-24	OdbcConnection.cpp
 *				Contributed by Norbert Meyer
 *				delete Statements before close connection 
 *				(statement-destructor needs connection-pointer 
 *				for call connection->deleteStatement.  
 *				If connection->deleteStatement not called, 
 *				you get an AV if you use Statements and call 
 *				  SQLDisconnect(...); 
 *				  SQLFreeHandle(..., connection);
 *
 *	2002-12-05	OdbcConnection.cpp 
 *				Contributed by C. Guzman Alvarez
 *				SQLGetInfo returns more info.
 *				Solve error in SQL_ORDER_BY_COLUMNS_IN_SELECT.
 *
 *	2002-08-12	OdbcConnection.cpp 
 *				Contributed by C. G. Alvarez
 *				Added SQL_API_SQLGETCONNECTOPTION to list of 
 *				supported functions
 *
 *				Added more items to sqlGetInfo()
 *
 *  2002-07-02  OdbcConnection.cpp 
 *				Added better management of txn isolation
 *				Added fix to enable setting the asyncEnable property
 *				contributed by C. G. Alvarez
 *
 *  2002-07-01  OdbcConnection.cpp 
 *				Added SQL_API_SQLSETCONNECTOPTION to 
 *				supportedFunctions	C. G. Alvarez
 *
 *	2002-06-26	OdbcConnection::sqlGetInfo
 *				Added call to clearErrors() at start of 
 *				the method(Roger Gammans).
 *
 *	2002-06-25  OdbcConnection.cpp  
 *				Contributed by C. G. Alvarez
 *				Return Database Server Name from sqlGetInfo
 *
 *
 *	2002-06-08  OdbcConnection.cpp 
 *				Contributed by C. G. Alvarez
 *				sqlSetConnectAttr() and connect()
 *				now supports SQL_ATTR_TXN_ISOLATION
 *
 *
 *	2002-06-08	OdbcConnection.cpp
 *				Contributed by C. G. Alvarez
 *				Changed sqlDriverConnect() to better support
 *				Crystal Reports.
 */

// OdbcConnection.cpp: implementation of the OdbcConnection class.
//
//////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <limits.h>
#include <string>
#include <vector>
#include <stdio.h>
#ifndef _WINDOWS
#include <unistd.h>
#include <dlfcn.h>
#endif
#include <string.h>
#include "OdbcJdbc.h"
#include "OdbcEnv.h"
#include "OdbcConnection.h"
#include <odbcinst.h>
#include "IscDbc/Connection.h"
#include "IscDbc/SQLException.h"
#include "OdbcStatement.h"
#include "OdbcDesc.h"
#include "ConnectDialog.h"
#include "SecurityPassword.h"

#ifndef SQL_ATTR_RESET_CONNECTION
#define SQL_ATTR_RESET_CONNECTION	116
#endif
#ifndef SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE
#define SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE	117
#endif
#ifndef SQL_ATTR_ASYNC_DBC_EVENT
#define SQL_ATTR_ASYNC_DBC_EVENT			119
#endif
#ifndef SQL_ATTR_ASYNC_DBC_NOTIFICATION_CALLBACK	// sqlspi.h
#define SQL_ATTR_ASYNC_DBC_NOTIFICATION_CALLBACK	120
#define SQL_ATTR_ASYNC_DBC_NOTIFICATION_CONTEXT	121
#endif
#ifndef SQL_ASYNC_DBC_ENABLE_ON
#define SQL_ASYNC_DBC_ENABLE_ON				1UL
#define SQL_ASYNC_DBC_ENABLE_OFF			0UL
#endif
#ifndef SQL_ASYNC_DBC_CAPABLE
#define SQL_ASYNC_DBC_NOT_CAPABLE			0x00000000L
#define SQL_ASYNC_DBC_CAPABLE				0x00000001L
#endif
// The snapshot transactions of SQL Server
#ifndef SQL_COPT_SS_TXN_ISOLATION
#define SQL_COPT_SS_TXN_ISOLATION			1227
#define SQL_TXN_SS_SNAPSHOT					0x00000020L
#endif

#ifndef SQL_GD_OUTPUT_PARAMS
#define SQL_GD_OUTPUT_PARAMS				0x00000010L
#endif
#ifndef SQL_ASYNC_DBC_FUNCTIONS
#define SQL_ASYNC_DBC_FUNCTIONS				10023
#endif
#ifndef SQL_DRIVER_AWARE_POOLING_SUPPORTED
#define SQL_DRIVER_AWARE_POOLING_SUPPORTED	10024
#endif
#ifndef SQL_ASYNC_NOTIFICATION
#define SQL_ASYNC_NOTIFICATION				10025
#endif
#ifndef SQL_ASYNC_NOTIFICATION_CAPABLE
#define SQL_ASYNC_NOTIFICATION_NOT_CAPABLE	0x00000000L
#define SQL_ASYNC_NOTIFICATION_CAPABLE		0x00000001L
#endif
#ifndef SQL_RESET_CONNECTION_YES
#define SQL_RESET_CONNECTION_YES	1UL
#endif

#define SQL_FBGETPAGEDB			180
#define SQL_FBGETWALDB			181
#define SQL_FBGETSTATINFODB		182

#define BUILD_ODBC_VER(zero1,major,zero2,minor,zero3,build) zero1 #major "." zero2 #minor "." zero3 #build
#define STR_BUILD_ODBC_VER(zero1,major,zero2,minor,zero3,build) BUILD_ODBC_VER( zero1, major, zero2, minor, zero3, build )

#define ODBC_DRIVER_VERSION	"03.80"		// must be ##.##, the driver manager of Windows has no room for more
#define ODBC_VERSION_NUMBER	STR_BUILD_ODBC_VER( ZERO_MAJOR, MAJOR_VERSION, ZERO_MINOR, MINOR_VERSION, ZERO_BUILDNUM, BUILDNUM_VERSION )

namespace OdbcJdbcLibrary {

using namespace IscDbcLibrary;
using namespace classSecurityPassword;

static const int supportedFunctions [] = {
            // Deprecated but important stuff

            SQL_API_SQLALLOCCONNECT,
            SQL_API_SQLALLOCENV,
            SQL_API_SQLALLOCSTMT,
            SQL_API_SQLFREECONNECT,
            SQL_API_SQLFREEENV,
            SQL_API_SQLFREESTMT,
            SQL_API_SQLCOLATTRIBUTES,
            SQL_API_SQLERROR,
            SQL_API_SQLSETPARAM,
            SQL_API_SQLTRANSACT,
            SQL_API_SQLSETCONNECTOPTION,
            SQL_API_SQLGETCONNECTOPTION,

            SQL_API_SQLENDTRAN,

            SQL_API_SQLALLOCHANDLE,
            SQL_API_SQLGETDESCFIELD,
            SQL_API_SQLBINDCOL,
            SQL_API_SQLGETDESCREC,
            SQL_API_SQLCANCEL,
#ifdef SQL_API_SQLCANCELHANDLE
            SQL_API_SQLCANCELHANDLE,
#endif
            1550,	// its number on Windows; unixODBC has another one
            SQL_API_SQLGETDIAGFIELD,
            SQL_API_SQLCLOSECURSOR,
            SQL_API_SQLGETDIAGREC,
            SQL_API_SQLCOLATTRIBUTE,
            SQL_API_SQLGETENVATTR,
            SQL_API_SQLCONNECT,
            SQL_API_SQLGETFUNCTIONS,
            SQL_API_SQLCOPYDESC,
            SQL_API_SQLGETINFO,
            SQL_API_SQLDATASOURCES,
            SQL_API_SQLGETSTMTATTR,
            SQL_API_SQLDESCRIBECOL,
            SQL_API_SQLGETTYPEINFO,
            SQL_API_SQLDISCONNECT,
            SQL_API_SQLNUMRESULTCOLS,
            SQL_API_SQLDRIVERS,
            SQL_API_SQLPARAMDATA,
            SQL_API_SQLPREPARE,
            SQL_API_SQLEXECDIRECT,
            SQL_API_SQLPUTDATA,
            SQL_API_SQLEXECUTE,
            SQL_API_SQLROWCOUNT,
            SQL_API_SQLFETCH,
            SQL_API_SQLSETCONNECTATTR,
            SQL_API_SQLFETCHSCROLL,
            SQL_API_SQLSETCURSORNAME,
            SQL_API_SQLFREEHANDLE,
            SQL_API_SQLSETDESCFIELD,
            SQL_API_SQLFREESTMT,
            SQL_API_SQLSETDESCREC,
            SQL_API_SQLGETCONNECTATTR,
            SQL_API_SQLSETENVATTR,
            SQL_API_SQLGETCURSORNAME,
            SQL_API_SQLSETSTMTATTR,
            SQL_API_SQLGETDATA,
			SQL_API_SQLSETSCROLLOPTIONS,

			SQL_API_SQLEXTENDEDFETCH,	//Deprecated ODBC 1.0 call. Replaced by SQL_API_SQLFETCHSCROLL in ODBC 3.0

            // The following is a list of valid values for FunctionId for functions conforming to the X/Open standards - compliance level,,

            SQL_API_SQLCOLUMNS,
            SQL_API_SQLSTATISTICS,
            SQL_API_SQLSPECIALCOLUMNS,
            SQL_API_SQLTABLES,

            //The following is a list of valid values for FunctionId for functions conforming to the ODBC standards - compliance level,,
            SQL_API_SQLBINDPARAMETER,
            SQL_API_SQLNATIVESQL,
            SQL_API_SQLBROWSECONNECT,
            SQL_API_SQLNUMPARAMS,
            SQL_API_SQLBULKOPERATIONS,
            SQL_API_SQLPRIMARYKEYS,
            SQL_API_SQLCOLUMNPRIVILEGES,
            SQL_API_SQLPROCEDURECOLUMNS,
            SQL_API_SQLDESCRIBEPARAM,
            SQL_API_SQLPROCEDURES,
            SQL_API_SQLDRIVERCONNECT,
            SQL_API_SQLSETPOS,
            SQL_API_SQLFOREIGNKEYS,
            SQL_API_SQLTABLEPRIVILEGES,
            SQL_API_SQLMORERESULTS,
        };

enum InfoType { infoNone, infoString, infoShort, infoLong, infoUnsupported };

struct TblInfoItem
{
	int			item;
#ifdef DEBUG
	const char	*name;
#endif
	InfoType	type;
	const char	*value;
};

#ifdef DEBUG
#define CITEM(item,value)	{item, #item, infoString, value},
#define SITEM(item,value)	{item, #item, infoShort, (char*) value},
#define NITEM(item,value)	{item, #item, infoLong, (char*) value},
#define UITEM(item,value)	{item, #item, infoUnsupported, (char*) value},
#define LAST_ITEM			{ 0, NULL, infoNone, NULL }
#else
#define CITEM(item,value)	{item, infoString, value},
#define SITEM(item,value)	{item, infoShort, (char*) value},
#define NITEM(item,value)	{item, infoLong, (char*) value},
#define UITEM(item,value)	{item, infoUnsupported, (char*) value},
#define LAST_ITEM			{ 0, infoNone, NULL }
#endif

static const TblInfoItem tblInfoItems [] = {
#include "InfoItems.h"
			LAST_ITEM
        };

struct InfoItem
{
#ifdef DEBUG
	const char	*name;
#endif
	InfoType	type;
	const char	*value;
};

#define INFO_SLOT(n)		((n < 10000) ? n : n - 10000 + 200)
#define INFO_SLOTS			400

static SQLUSMALLINT functionsArray [100];
static SQLSMALLINT  functionsBitmap [SQL_API_ODBC3_ALL_FUNCTIONS_SIZE];
static bool moduleInit();
static InfoItem infoItems [INFO_SLOTS];
static bool foo = moduleInit();

/***
#define SQL_FUNC_EXISTS(pfExists, uwAPI) \
				((*(((UWORD*) (pfExists)) + ((uwAPI) >> 4)) \
					& (1 << ((uwAPI) & 0x000F)) \
 				 ) ? SQL_TRUE : SQL_FALSE \
***/

bool moduleInit()
{
	for (unsigned int n = 0; n < sizeof (supportedFunctions) / sizeof (supportedFunctions [0]); ++n)
	{
		int fn = supportedFunctions [n];

		if ( fn < 100 )
		{
			//
			// SQL_API_ALL_FUNCTIONS is used by an ODBC 2.x application 
			// to determine support of ODBC 2.x and earlier functions
			//
			// where functionsArray should be 100 elements
			//
			functionsArray [fn] = SQL_TRUE;
		}

		ASSERT ((fn >> 4) < SQL_API_ODBC3_ALL_FUNCTIONS_SIZE);
		functionsBitmap [fn >> 4] |= 1 << (fn & 0xf);
	}

	for (const TblInfoItem *t = tblInfoItems; t->type; ++t)
	{
		int slot = INFO_SLOT (t->item);
		ASSERT (slot >= 0 && slot < INFO_SLOTS);
		InfoItem *item = infoItems + slot;
#ifdef DEBUG
		ASSERT (item->name == NULL);
		item->name = t->name;
#endif
		item->type = t->type;
		item->value = t->value;
	}

	bool test = SQL_FUNC_EXISTS (functionsBitmap, SQL_API_SQLALLOCHANDLE);

	return test;
}

static int getDriverBuildKey()
{
	return MAJOR_VERSION * 1000000 + MINOR_VERSION * 10000 + BUILDNUM_VERSION;
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

OdbcConnection::OdbcConnection(OdbcEnv *parent)
	: fullAsync( managerSupportsAsync() )
{
	env					= parent;
	connected			= false;
	levelBrowseConnect	= 0;
	loginTimeout		= 0;
	requestTimeout		= 0;
	asyncCalls			= 0;
	asyncEnabled		= false;
	connection			= NULL;
	statements			= NULL;
	descriptors			= NULL;
	userEvents			= NULL;
	autoCommit			= true;
	cursors				= SQL_CUR_USE_DRIVER; //Org
	statementNumber		= 0;
	accessMode			= SQL_MODE_READ_WRITE;
	transactionIsolation = SQL_TXN_READ_COMMITTED; //suggested by CGA.
	userEventsInterfase	= NULL;
	charsetCode			= 0; // NONE
	resetConnectParameters();

#ifdef _WINDOWS
#if _MSC_VER > 1000
	enlistConnect = false;
#endif // _MSC_VER > 1000
#endif // _WINDOWS

}

// Everything that a connection string or a data source can set. The handle can be used for
// another connection after SQLDisconnect, and the driver manager of Windows does that when
// the application does. Attributes set with SQLSetConnectAttr stay.
void OdbcConnection::resetConnectParameters()
{
	dsn						= "";
	description				= "";
	filedsn					= "";
	savedsn					= "";
	databaseName			= "";
	databaseServerName		= "";
	databaseAccess			= OPEN_DB;
	client					= "";
	account					= "";
	password				= "";
	role					= "";
	charset					= "";
	jdbcDriver				= "";
	pageSize				= "";
	setCompatBindStr		= "";
	connSettings			= "";
	useSchemaIdentifier		= "";
	useLockTimeoutWaitTransactions = "";
	connectionTimeout		= loginTimeout;
	optTpb					= 0;
	defOptions				= 0;
	safeThread				= true;
	dialect3				= true;
	quotedIdentifier		= true;
	sensitiveIdentifier		= false;
	autoQuotedIdentifier	= false;
	enableCompatBind		= true;
	enableWireCompression	= false;
	columnCharset			= false;
}

OdbcConnection::~OdbcConnection()
{
	asyncCall.stop();
	try
	{
		releaseObjects();
	}
	catch (...)		// nobody is left to be told
	{
	}
	freeClosedObjects();

	// Unlink from the environment's connection list. The caller of the
	// destructor (SQLFreeConnect / SQLFreeHandle(DBC)) holds the environment
	// lock, which protects env->connections. SQLDisconnect calls
	// releaseObjects() too but must NOT unlink: the handle stays alive and can
	// be reconnected, so it is only removed from the list here, when freed.
	if ( env )
		env->connectionClosed (this);
}

void OdbcConnection::freeClosedObjects()
{
	while ( closedStatements )
	{
		OdbcStatement* statement = closedStatements;
		closedStatements = (OdbcStatement*)statement->next;
		delete statement;
	}

	while ( closedDescriptors )
	{
		OdbcDesc* descriptor = closedDescriptors;
		closedDescriptors = (OdbcDesc*)descriptor->next;
		delete descriptor;
	}
}

void OdbcConnection::releaseObjects()
{
	// When this connection joined the shared transaction, hold the common
	// EnvShare lock across statement teardown and close() so a concurrent
	// SQLEndTran or statement on another member cannot observe this connection
	// mid-teardown (EnvShare::hasActiveCursor iterates every member's
	// statements). SQLDisconnect already holds it (recursive); SQLFreeConnect
	// releases the connection lock before delete and needs it here.
	EnvironmentShare* share = NULL;
	if ( connection && connection->isSharedTransaction() )
	{
		share = connection->getEnvironmentShare();
		if ( share )
			share->lockShare();
	}

	if ( userEvents )
		userEvents->release();
	userEvents = NULL;

	if ( userEventsInterfase )
		delete userEventsInterfase;
	userEventsInterfase = NULL;

	freeClosedObjects();

	while ( statements )
	{
		OdbcStatement* statement = statements;
		statements = (OdbcStatement*)statement->next;
		statement->close();
		statement->next = closedStatements;
		closedStatements = statement;
	}

	while ( descriptors )
	{
		OdbcDesc* descriptor = descriptors;
		descriptors = (OdbcDesc*)descriptor->next;
		descriptor->removeRecords();
		descriptor->closed = true;
		descriptor->next = closedDescriptors;
		closedDescriptors = descriptor;
	}

	if ( connection )
		connection->close();

	if ( share )
		share->unlockShare();
}

// SQLCancelHandle was called. Firebird can't stop an attempt to connect, so the connection is
// closed again when there is one. A commit or rollback that has begun is always completed.
SQLRETURN OdbcConnection::cancelledCall( SQLUSMALLINT functionId, bool connecting )
{
	if ( connecting )
	{
		SafeEnvThread lock( env );
		sqlDisconnect();
		levelBrowseConnect = 0;
	}
	clearErrors();
	return sqlReturn( SQL_ERROR, "HY008", "Operation canceled" );
}

OdbcConnection* OdbcConnection::getConnection()
{
	return this;
}

OdbcObjectType OdbcConnection::getType()
{
	return odbcTypeConnection;
}

// For connection pools: the next user of the connection must not get anything of the last one.
// If this fails, the pool closes the connection.
SQLRETURN OdbcConnection::resetConnection()
{
	if ( !connection )
		return sqlReturn( SQL_ERROR, "08003", "Connection does not exist" );

#ifdef _WINDOWS
#if _MSC_VER > 1000
	// The coordinator decides whether this is committed
	if ( enlistConnect )
		return sqlReturn( SQL_ERROR, "25000", "The connection takes part in a distributed transaction" );
#endif // _MSC_VER > 1000
#endif // _WINDOWS

	try
	{
		// Statements in autocommit mode commit when their cursor is closed, so this comes first
		connection->resetTransactions( SQL_TXN_READ_COMMITTED, optTpb );

		for ( OdbcStatement *statement = statements; statement; statement = (OdbcStatement*)statement->next )
		{
			if ( !SQL_SUCCEEDED( statement->sqlFreeStmt( SQL_CLOSE ) )
				|| !SQL_SUCCEEDED( statement->sqlSetStmtAttr( SQL_ATTR_QUERY_TIMEOUT, 0, 0 ) ) )
				return sqlReturn( SQL_ERROR, "HY000", "A statement could not be closed" );
			statement->asyncCall.enabled = false;
		}

		connection->resetSession();
		connection->executeSettings( connSettings );	// the reset has undone them
	}
	catch (const SQLException &ex)
	{
		postError( "HY000", ex );
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError( "HY000", ex );
		return SQL_ERROR;
	}

	transactionIsolation = SQL_TXN_READ_COMMITTED;
	autoCommit = true;
	accessMode = SQL_MODE_READ_WRITE;
	loginTimeout = 0;
	requestTimeout = 0;
	asyncEnabled = false;
	asyncCall.enabled = false;
	asyncCall.setNotification( NULL );
	asyncCall.setNotificationContext( NULL );

	return sqlSuccess();
}

// Attributes of ODBC that can be set on a connection, whether the driver uses them or not
static bool isOdbcConnectAttr( SQLINTEGER attribute )
{
	return ( attribute >= SQL_QUERY_TIMEOUT && attribute <= SQL_ROW_NUMBER )	// 0 - 14, programs of ODBC 2 set options of statements here
		|| ( attribute >= SQL_ACCESS_MODE && attribute <= 121 )					// 101 - 121 (SQL_ATTR_ASYNC_DBC_NOTIFICATION_CONTEXT)
		|| ( attribute >= 1207 && attribute <= 1209 )							// SQL_ATTR_ENLIST_IN_DTC, _ENLIST_IN_XA, _CONNECTION_DEAD
		|| attribute == SQL_ATTR_AUTO_IPD
		|| attribute == SQL_ATTR_METADATA_ID;
}

SQLRETURN OdbcConnection::sqlSetConnectAttr( SQLINTEGER attribute, SQLPOINTER value, SQLINTEGER stringLength )
{
	clearErrors();

	switch ( attribute )
	{
#ifdef _WINDOWS
#if _MSC_VER > 1000

	case 1207: // SQL_ENLIST_IN_DTC Enlist connection in the DTC transaction

		if ( !IsInstalledMsTdsInterface() )
		{
			return sqlReturn( SQL_ERROR, 
							  "IM001", 
							  "Unable start DTC transaction : library 'xolehlp.dll' failed to load" );
		}

		enlistTransaction( value );
		autoCommit = false;
		if ( connection )
			connection->setAutoCommit( autoCommit );
		break;

#endif // _MSC_VER > 1000
#endif

	case SQL_ATTR_ANSI_APP:
		if ( (intptr_t) value == SQL_AA_FALSE )
			return sqlReturn (SQL_ERROR, "IM001", "Driver does not support this function");
		break;

	case SQL_ATTR_HANDLE_DBC_SHARE: // 4000
		if (connection)
		{
			if ( (intptr_t) value )
				connection->connectionToEnvShare();
			else
				connection->connectionFromEnvShare();
		}
		break;

	case SQL_ATTR_RESET_CONNECTION:
		if ( (intptr_t) value != SQL_RESET_CONNECTION_YES )
			return sqlReturn( SQL_ERROR, "HY024", "Invalid attribute value" );
		return resetConnection();

	case SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE:
		if ( (uintptr_t) value != SQL_ASYNC_DBC_ENABLE_OFF && (uintptr_t) value != SQL_ASYNC_DBC_ENABLE_ON )
			return sqlReturn( SQL_ERROR, "HY024", "Invalid attribute value" );
		if ( value && !fullAsync )
			return sqlReturn( SQL_ERROR, "HY114", "Driver does not support connection-level asynchronous function execution" );
		asyncCall.enabled = (uintptr_t) value == SQL_ASYNC_DBC_ENABLE_ON;
		break;

	// The driver manager sets these when the program has set an event or a callback
	case SQL_ATTR_ASYNC_DBC_NOTIFICATION_CALLBACK:
	case SQL_ATTR_ASYNC_DBC_NOTIFICATION_CONTEXT:
		if ( !fullAsync )
			return sqlReturn( SQL_ERROR, "HYC00", "Optional feature not implemented" );
		if ( attribute == SQL_ATTR_ASYNC_DBC_NOTIFICATION_CALLBACK )
			asyncCall.setNotification( (AsyncNotification)value );
		else
			asyncCall.setNotificationContext( value );
		break;

	case SQL_ATTR_ASYNC_DBC_EVENT:	// only for the driver manager. One that passes it on doesn't know it
		return sqlReturn( SQL_ERROR, "HYC00", "Optional feature not implemented" );

	case SQL_ATTR_LOGIN_TIMEOUT:
		loginTimeout = (intptr_t) value;
		break;

	case SQL_ATTR_CONNECTION_TIMEOUT:
		{
			const SQLULEN maxTimeout = 100000000;	// three years, as for SQL_ATTR_QUERY_TIMEOUT
			SQLULEN seconds = (SQLULEN) value;
			requestTimeout = (int)( seconds > maxTimeout ? maxTimeout : seconds );
			if ( seconds > maxTimeout )
				return sqlReturn( SQL_SUCCESS_WITH_INFO, "01S02", "Option value changed" );
		}
		break;

	case SQL_ATTR_AUTOCOMMIT:
		autoCommit = (intptr_t) value == SQL_AUTOCOMMIT_ON;
		if (connection)
			connection->setAutoCommit (autoCommit);
		break;

	case SQL_ATTR_ODBC_CURSORS:
		cursors = (intptr_t) value;
		break;

		//Added by CA
	case SQL_ATTR_TXN_ISOLATION:
		transactionIsolation = (intptr_t)value;
		if ( connection )
			connection->setTransactionIsolation( (intptr_t) value );
		break;

	case SQL_COPT_SS_TXN_ISOLATION:
		// .NET uses it for IsolationLevel.Snapshot with every driver. A snapshot is what
		// Firebird gives for SQL_TXN_REPEATABLE_READ.
		if ( (intptr_t) value != SQL_TXN_SS_SNAPSHOT )
			return sqlReturn( SQL_ERROR, "HY024", "Invalid attribute value" );
		transactionIsolation = SQL_TXN_REPEATABLE_READ;
		if ( connection )
			connection->setTransactionIsolation( transactionIsolation );
		break;

		//Added by CA
	case SQL_ATTR_ASYNC_ENABLE:
		// For the statements that there are, too
		if ( (intptr_t) value != SQL_ASYNC_ENABLE_OFF && (intptr_t) value != SQL_ASYNC_ENABLE_ON )
			return sqlReturn( SQL_ERROR, "HY024", "Invalid attribute value" );
		asyncEnabled = (intptr_t) value == SQL_ASYNC_ENABLE_ON;
		for ( OdbcStatement *statement = statements; statement; statement = (OdbcStatement*)statement->next )
			statement->asyncCall.enabled = asyncEnabled;
		break;

	case SQL_ATTR_ACCESS_MODE:
		accessMode = (intptr_t)value;
		break;

	case SQL_FB_INIT_EVENTS:
		if ( !connection )
			return sqlReturn( SQL_ERROR, "08003", "Connection does not exist" );

		if ( stringLength != sizeof ( ODBC_EVENTS_BLOCK_INFO ) )
			return sqlReturn( SQL_ERROR, "01S02", "Option value changed" );

		initUserEvents( (PODBC_EVENTS_BLOCK_INFO)value );
		break;

	case SQL_FB_UPDATECOUNT_EVENTS:
		if ( !connection )
			return sqlReturn( SQL_ERROR, "08003", "Connection does not exist" );

		if ( !userEventsInterfase )
			return sqlReturn( SQL_ERROR, "01S02", "Option value changed" );

		updateResultEvents( (char*)value );
		break;

	case SQL_FB_REQUEUE_EVENTS:

		if ( !userEventsInterfase )
			return sqlReturn( SQL_ERROR, "01S02", "Option value changed" );

		requeueEvents();
		break;

	default:
		// Those that ODBC defines but the driver doesn't use are ignored: an error
		// would stop programs that set them for every driver
		if ( !isOdbcConnectAttr( attribute ) )
			return sqlReturn( SQL_ERROR, "HY092", "Invalid attribute/option identifier" );
	}

	return sqlSuccess();
}

SQLRETURN OdbcConnection::sqlDriverConnect(SQLHWND hWnd, const SQLCHAR * connectString, int connectStringLength, SQLCHAR * outConnectBuffer, int connectBufferLength, SQLSMALLINT * outStringLength, int driverCompletion)
{
	clearErrors();

	if (connected)
		return sqlReturn (SQL_ERROR, "08002", "Connection name is use");

	if (connectStringLength < 0 && connectStringLength != SQL_NTS)
		return sqlReturn (SQL_ERROR, "HY090", "Invalid string or buffer length");

	switch (driverCompletion)
	{
	case SQL_DRIVER_COMPLETE:
	case SQL_DRIVER_COMPLETE_REQUIRED:
		break;

	case SQL_DRIVER_PROMPT:
		if (hWnd == NULL)
			return sqlReturn (SQL_ERROR, "HY092", "Invalid attribute/option identifier");
		break;
	}

	resetConnectParameters();

	int length = stringLength (connectString, connectStringLength);
	const char *end = (const char*) connectString + length;
	JString driver = DRIVER_FULL_NAME;

	// no name or value is longer than the whole string
	std::vector<char> nameBuffer (length + 1), valueBuffer (length + 1);

	for (const char *p = (const char*) connectString; p < end;)
	{
		char *name = nameBuffer.data();
		char *value = valueBuffer.data();
		int nameLength;
		char *q = name;
		char c;
		while (p < end && (c = *p++) && c != '=' && c != ';')
			*q++ = c;
		*q = 0;
		nameLength = q - name;

		if ( !nameLength )
			continue;

		q = value;
		if (c == '=')
		{
			char term = ';';

			while (p < end && *p == ' ') p++;

			if (p < end && *p == '{')
			{
				term = '}';
				p++;
			}

			while (p < end && (c = *p++) != term)
				*q++ = c;

			if (term != ';')
				while (p < end && (c = *p++) != ';');
		}
		*q = 0;

#		define IS_KEYWORD(keyword) \
				( nameLength == LEN_KEY( keyword ) && !strncasecmp( name, keyword, LEN_KEY( keyword ) ) )

		if ( IS_KEYWORD( SETUP_DSN ) )
			dsn = value;
		else if ( IS_KEYWORD( SETUP_DESCRIPTION ) )
			description = value;
		else if ( IS_KEYWORD( KEY_FILEDSN ) )
			filedsn = value;
		else if ( IS_KEYWORD( KEY_SAVEDSN ) )
			savedsn = value;
		else if ( IS_KEYWORD( KEY_DSN_DATABASE ) || IS_KEYWORD( SETUP_DBNAME ) )
			databaseName = value;
		else if ( IS_KEYWORD( SETUP_DBNAMEALWAYS ) || IS_KEYWORD( KEY_DSN_CREATE_DB ) )
		{
			databaseName = value;
			databaseAccess = CREATE_DB;
		}
		else if ( IS_KEYWORD( KEY_DSN_DROP_DB ) )
		{
			databaseName = value;
			databaseAccess = DROP_DB;
		}
		else if ( IS_KEYWORD( SETUP_PAGE_SIZE ) )
			pageSize = value;
		else if ( IS_KEYWORD( SETUP_TIMEOUT ) )
			connectionTimeout = atoi( value );
		else if ( IS_KEYWORD( SETUP_CLIENT ) )
			client = value;
		else if ( IS_KEYWORD( KEY_DSN_UID ) || IS_KEYWORD( SETUP_USER ) )
			account = value;
		else if ( IS_KEYWORD( KEY_DSN_PWD )	|| IS_KEYWORD( SETUP_PASSWORD ) )
		{
			if ( strlen(value) > 40 )
			{
				int size = (int)strlen( value ) / 2 + 1;
				JString decoded;
				char *buffer = decoded.getBuffer( size - 1 );
				CSecurityPassword security;
				if ( security.decode( value, buffer, size ) )
					password = buffer;
				else
					password = value;
			}
			else
				password = value;
		}
		else if ( IS_KEYWORD( SETUP_ROLE ) )
			role = value;
		else if ( IS_KEYWORD( KEY_DSN_CHARSET ) || IS_KEYWORD( SETUP_CHARSET ) )
			charset = value;
		else if ( IS_KEYWORD( SETUP_DRIVER ) )
			driver = value;
		else if ( IS_KEYWORD( KEY_DSN_JDBC_DRIVER ) || IS_KEYWORD( SETUP_JDBC_DRIVER ) )
			jdbcDriver = value;
		else if ( IS_KEYWORD( SETUP_READONLY_TPB ) )
		{
			if( *value == 'Y')
				optTpb |=TRA_ro;

			defOptions |= DEF_READONLY_TPB;
		}
		else if ( IS_KEYWORD( SETUP_DIALECT ) )
		{
			if( *value == '1')
				dialect3 = false;

			defOptions |= DEF_DIALECT;
		}
		else if ( IS_KEYWORD( SETUP_NOWAIT_TPB ) )
		{
			if( *value == 'Y')
				optTpb |=TRA_nw;

			defOptions |= DEF_NOWAIT_TPB;
		}
		else if ( IS_KEYWORD( KEY_DSN_QUOTED ) || IS_KEYWORD( SETUP_QUOTED ) )
		{
			if( *value == 'N')
				quotedIdentifier = false;

			defOptions |= DEF_QUOTED;
		}
		else if ( IS_KEYWORD( KEY_DSN_SENSITIVE ) || IS_KEYWORD( SETUP_SENSITIVE ) )
		{
			if( *value == 'Y')
				sensitiveIdentifier = true;

			defOptions |= DEF_SENSITIVE;
		}
		else if ( IS_KEYWORD( KEY_DSN_AUTOQUOTED ) || IS_KEYWORD( SETUP_AUTOQUOTED ) )
		{
			if( *value == 'Y')
				autoQuotedIdentifier = true;

			defOptions |= DEF_AUTOQUOTED;
		}
		else if ( IS_KEYWORD( KEY_DSN_USESCHEMA ) || IS_KEYWORD( SETUP_USESCHEMA ) )
			useSchemaIdentifier = value;
		else if ( IS_KEYWORD( KEY_DSN_LOCKTIMEOUT ) || IS_KEYWORD( SETUP_LOCKTIMEOUT ) )
			useLockTimeoutWaitTransactions = value;
		else if ( IS_KEYWORD( KEY_DSN_SAFETHREAD ) || IS_KEYWORD( SETUP_SAFETHREAD ) )
		{
			if( *value == 'N')
				safeThread = false;

			defOptions |= DEF_SAFETHREAD;
		}
		else if ( IS_KEYWORD( SETUP_SET_COMPAT_BIND ) || IS_KEYWORD( KEY_DSN_SETCOMPATBIND ) )
			setCompatBindStr = value;
		else if ( IS_KEYWORD( SETUP_CONN_SETTINGS ) )
			connSettings = value;
		else if ( IS_KEYWORD(SETUP_ENABLE_COMPAT_BIND) || IS_KEYWORD( KEY_DSN_ENABLECOMPATBIND ) )
		{
			if (*value == 'N')
				enableCompatBind = false;

			defOptions |= DEF_COMPATMODE;
		}
		else if (IS_KEYWORD(SETUP_ENABLE_WIRECOMPRESSION) || IS_KEYWORD(KEY_DSN_ENABLEWIRECOMPRESSION))
		{
			enableWireCompression = *value == 'Y';

			defOptions |= DEF_WIRECOMPRESSION;
		}
		else if ( IS_KEYWORD( SETUP_COLUMN_CHARSET ) )
		{
			columnCharset = *value == 'Y';
			defOptions |= DEF_COLUMNCHARSET;
		}
		else if ( IS_KEYWORD( "ODBC" ) )
			;
		else
			postError ("01S00", "Invalid connection string attribute");
	}

	expandConnectParameters();

	std::string returnString;

	if (!dsn.IsEmpty())
	{
		returnString += SETUP_DSN"=";
		returnString += (const char *)dsn;
	}

	if (!driver.IsEmpty())
	{
		if ( !returnString.empty() )
			returnString += ";" SETUP_DRIVER"=";
		else
			returnString += SETUP_DRIVER"=";
		returnString += (const char *)driver;
	}

	if (!databaseName.IsEmpty())
	{
		returnString += ";" SETUP_DBNAME"=";
		returnString += (const char *)databaseName;
	}

	if (!charset.IsEmpty())
	{
		returnString += ";" KEY_DSN_CHARSET"=";
		returnString += (const char *)charset;
	}

#ifdef _WINDOWS
	if ( driverCompletion != SQL_DRIVER_NOPROMPT 
		&& ( account.IsEmpty() || password.IsEmpty() ) )
	{
		CConnectDialog dlg;
		dlg.m_user = account;
		dlg.m_password = password;
		dlg.m_role = role;

		if ( IDOK != dlg.DoModal() )
		{
			postError ("28000", "Invalid authorization specification");
			return SQL_ERROR;
		}

		account = dlg.m_user;
		password = dlg.m_password;
		role = dlg.m_role;
	}
#endif // _WINDOWS

	SQLRETURN ret = connect (jdbcDriver, databaseName, account, password, role, charset);

	if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO)
		return ret;

	if ( levelBrowseConnect )
		levelBrowseConnect = 0;

	if ( outConnectBuffer && connectBufferLength )
	{
		if (!password.IsEmpty())
		{
			returnString += ";" KEY_DSN_PWD"=";

			if ( connection->getUseAppOdbcVersion() == SQL_OV_ODBC3 )
			{
				int size = (40 + (int)strlen( password )) * 2 + 1;
				JString encoded;
				char *buffer = encoded.getBuffer( size - 1 );
				CSecurityPassword security;
				if ( security.encode( password, buffer, size ) )
					returnString += (const char *)buffer;
			}
			else
				returnString += (const char *)password;
		}

		if (!account.IsEmpty())
		{
			returnString += ";" KEY_DSN_UID"=";
			returnString += (const char *)account;
		}

		if (!role.IsEmpty())
		{
			returnString += ";" SETUP_ROLE"=";
			returnString += (const char *)role;
		}

		if (!client.IsEmpty())
		{
			returnString += ";" SETUP_CLIENT"=";
			returnString += (const char *)client;
		}

		if (!filedsn.IsEmpty())
		{
			returnString += ";" KEY_FILEDSN"=";
			returnString += (const char *)filedsn;
		}

		// A connection string can't contain a '}' in braces, only a data source can have one
		if (!connSettings.IsEmpty() && !strchr( connSettings, '}' ))
		{
			returnString += ";" SETUP_CONN_SETTINGS"={";
			returnString += (const char *)connSettings;
			returnString += '}';
		}

		returnString += ';';

		if (setString ((UCHAR*) returnString.c_str(), (int)returnString.length(), outConnectBuffer, connectBufferLength, outStringLength))
			postError ("01004", "String data, right truncated");
	}

	if (!savedsn.IsEmpty())
		saveConnectParameters();

	return sqlSuccess();
}

SQLRETURN OdbcConnection::sqlBrowseConnect(SQLCHAR * inConnectionString, SQLSMALLINT stringLength1, 
										 SQLCHAR * outConnectionString, SQLSMALLINT bufferLength, 
										 SQLSMALLINT * stringLength2Ptr)
{
	bool bFullConnectionString = false;
	clearErrors();

	if ( !levelBrowseConnect && connected)
		return sqlReturn (SQL_ERROR, "08002", "Connection name is use");

	if (stringLength1 < 0 && stringLength1 != SQL_NTS)
		return sqlReturn (SQL_ERROR, "HY090", "Invalid string or buffer length");

	if ( !levelBrowseConnect )		// not the answer to an earlier call
		resetConnectParameters();

	int length = stringLength (inConnectionString, stringLength1);
	const char *end = (const char*) inConnectionString + length;
	JString driver = DRIVER_FULL_NAME;

	levelBrowseConnect = 0;

	// no name or value is longer than the whole string
	std::vector<char> nameBuffer (length + 1), valueBuffer (length + 1);

	for (const char *p = (const char*) inConnectionString; p < end;)
	{
		char *name = nameBuffer.data();
		char *value = valueBuffer.data();
		char *q = name;
		char c;

		while (p < end && ((c = *p),c == ' ' || c == '*'))
			++p;

		while (p < end && (c = *p++),c != '=' && c != ';')
			*q++ = c;

		*q = 0;
		q = value;
		if (c == '=')
			while (p < end && (c = *p++) != ';')
				*q++ = c;
		*q = 0;
		if (!strncasecmp (name, "DSN", 3))
		{
			if (dsn != (const char *)value)
			{
				dsn = value;
				levelBrowseConnect = 1;
				break;
			}
		}
		else if (!strncasecmp (name, "DRIVER", 6))
		{
			if (driver != (const char *)value)
			{
				driver = value;
				levelBrowseConnect = 1;
				break;
			}
		}
		else if (!strncasecmp (name, "JDBC_DRIVER", 11))
		{
			if (jdbcDriver != (const char *)value)
			{
				jdbcDriver = value;
				levelBrowseConnect = 1;
				break;
			}
		}
		else if (!strncasecmp (name, "DBNAME", 6))
		{
			levelBrowseConnect = 3;
			databaseName = value;
			bFullConnectionString = true;
		}
		else if (!strncasecmp (name, "UID", 3))
		{
			account = value;
			levelBrowseConnect = 2;
		}
		else if (!strncasecmp (name, "PWD", 3))
		{
			password = value;
			levelBrowseConnect = 2;
		}
		else if (!strncasecmp (name, "ROLE", 4))
		{
			role = value;
			levelBrowseConnect = 2;
		}
		else if (!strncasecmp (name, "CHARSET", 7))
		{
			charset = value;
			levelBrowseConnect = 2;
		}
		else if (!strncasecmp (name, "ODBC", 4))
			;
		else
			postError ("01S00", "Invalid connection string attribute");
	}

	if( levelBrowseConnect == 1 )
		expandConnectParameters();

	std::string returnString;
	switch ( levelBrowseConnect )
	{
	case 1:
		returnString += "*ROLE=";
		if (!role.IsEmpty())
			returnString += (const char *)role;
		else
			returnString += "?";

		returnString += "*CHARSET=";
		if (!charset.IsEmpty())
			returnString += (const char *)charset;
		else
			returnString += "?";

		returnString += ";UID=";
		if (!account.IsEmpty())
			returnString += (const char *)account;
		else
			returnString += "?";

		returnString += ";PWD=";
		if (!password.IsEmpty())
			returnString += (const char *)password;
		else
			returnString += "?";

		break;

	case 2:
		returnString += "DBNAME=";
		if (!databaseName.IsEmpty())
			returnString += (const char *)databaseName;
		else
			returnString += "?";
		break;

	case 3:
		if (!dsn.IsEmpty())
		{
			returnString += "DSN=";
			returnString += (const char *)dsn;
		}

		if (!driver.IsEmpty())
		{
			returnString += ";DRIVER=";
			returnString += (const char *)driver;
		}

		if (!role.IsEmpty())
		{
			returnString += ";ROLE=";
			returnString += (const char *)role;
		}

		if (!charset.IsEmpty())
		{
			returnString += ";CHARSET=";
			returnString += (const char *)charset;
		}

		if (!account.IsEmpty())
		{
			returnString += ";UID=";
			returnString += (const char *)account;
		}

		if (!password.IsEmpty())
		{
			returnString += ";PWD=";
			returnString += (const char *)password;
		}

		if (!databaseName.IsEmpty())
		{
			returnString += ";DBNAME=";
			returnString += (const char *)databaseName;
		}
		break;
	}

	if ( outConnectionString && bufferLength )
	{
		if (setString ((UCHAR*) returnString.c_str(), (int)returnString.length(), outConnectionString, bufferLength, stringLength2Ptr))
			postError ("01004", "String data, right truncated");
	}

	if ( bFullConnectionString == false )
		return SQL_NEED_DATA;
	else
	{
		levelBrowseConnect = 0;		// whether it succeeds or not
		SQLRETURN ret = connect (jdbcDriver, databaseName, account, password, role, charset);

		if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO)
			return ret;
	}

	return sqlSuccess();
}

int nativeSqlBufferSize( const char *sql, int length )
{
	const long long escapes = std::count( sql, sql + length, '{' );
	const long long size = 4LL * length + 64 * escapes + 4096;
	return (int)std::min<long long>( size, INT_MAX );
}

SQLRETURN OdbcConnection::sqlNativeSql( SQLCHAR * inStatementText, SQLINTEGER textLength1,
										SQLCHAR * outStatementText, SQLINTEGER bufferLength,
										SQLINTEGER * textLength2Ptr )
{
	clearErrors();

	if ( !inStatementText )
		return sqlReturn( SQL_ERROR, "HY009", "Invalid use of null pointer" );

	if ( textLength1 == SQL_NTS )
		textLength1 = (SQLINTEGER)strlen( (const char *)inStatementText );
	else if ( textLength1 < 0 )
		return sqlReturn( SQL_ERROR, "HY090", "Invalid string or buffer length" );

	if ( outStatementText && bufferLength < 0 )
		return sqlReturn( SQL_ERROR, "HY090", "Invalid string or buffer length" );

	JString tempNative;
	int textLength = nativeSqlBufferSize( (const char *)inStatementText, textLength1 );
	const char * outText;
	SQLRETURN ret = SQL_SUCCESS;

	try
	{
		if ( !connection->getNativeSql( (const char *)inStatementText, textLength1, 
							tempNative.getBuffer ( textLength ), textLength, &textLength ) )
		{
			textLength = textLength1;
			outText = (const char *)inStatementText;
		}
		else
			outText = (const char *)tempNative;

	}
	catch (const SQLException &ex)
	{
		postError("HY000", ex);
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError("HY000", ex);
		return SQL_ERROR;
	}

	if( textLength2Ptr )
		*textLength2Ptr = textLength;

	if ( outStatementText )
	{
		if ( textLength >= bufferLength )
		{
			textLength = bufferLength - 1;
			postError( "01004", "String data, right truncated" );
			ret = SQL_SUCCESS_WITH_INFO;
		}

		if ( bufferLength > 0 )
		{
			memcpy( outStatementText, outText, textLength );
			outStatementText[textLength] = '\0';
		}
	}

	return ret;
}

JString OdbcConnection::readAttribute(const char * attribute)
{
	char buffer [8192] = "";	// a stored password is more than twice as long as the password

	if ( SQLGetPrivateProfileString (dsn, attribute, "", buffer, sizeof (buffer), env->odbcIniFileName) < 0 )
		return JString ("", 0);

	buffer [sizeof (buffer) - 1] = 0;
	return JString (buffer);
}

JString OdbcConnection::readAttributeFileDSN(const char * attribute)
{
	char buffer [8192] = "";
	unsigned short ret;

	if ( SQLReadFileDSN (filedsn, "ODBC", attribute, buffer, sizeof (buffer), &ret) )
	{
		buffer [sizeof (buffer) - 1] = 0;
		return JString (buffer);
	}

	return JString ("", 0);
}

void OdbcConnection::writeAttributeFileDSN(const char * attribute, const char * value)
{
#ifdef _IODBCUNIX_H
	// note: (char*)value - only for iODBC from Linux
	SQLWriteFileDSN (savedsn, "ODBC", attribute, (char*)value);
#else
	SQLWriteFileDSN (savedsn, "ODBC", attribute, value);
#endif
}

SQLRETURN OdbcConnection::sqlGetFunctions(SQLUSMALLINT functionId, SQLUSMALLINT * supportedPtr)
{
	clearErrors();

	switch (functionId)
	{
	case SQL_API_ODBC3_ALL_FUNCTIONS:
		memcpy (supportedPtr, functionsBitmap, sizeof (functionsBitmap));
		return sqlSuccess();

	case SQL_API_ALL_FUNCTIONS:
		memcpy (supportedPtr, functionsArray, sizeof (functionsArray));
		return sqlSuccess();
	}

	/***
	if (functionId >= 0 && functionId < SQL_API_ODBC3_ALL_FUNCTIONS_SIZE  * 16)
		return sqlReturn (SQL_ERROR, "HY095", "Function type out of range");
	***/

	*supportedPtr = (SQL_FUNC_EXISTS (functionsBitmap, functionId)) ? SQL_TRUE : SQL_FALSE;

	return sqlSuccess();
}

SQLRETURN OdbcConnection::sqlDisconnect()
{
	clearErrors();

	if (!connected)
	{
		if ( levelBrowseConnect )
		{
			levelBrowseConnect = 0;
			return sqlSuccess();
		}
		return sqlReturn (SQL_ERROR, "08003", "Connection does not exist");
	}

	// The transaction of a lost connection is gone. Nobody could end it, so this
	// must not keep the program from releasing the connection.
	const bool lost = connection->getTransactionPending() && !connection->ping();

	if (connection->getTransactionPending() && !lost)
		return sqlReturn (SQL_ERROR, "25000", "Invalid transaction state");

	// The next connection string is not in the character set of this connection
	charsetCode = 0;
	codec = WideCodec();

	// The connection is released even when a step fails, for example because it was lost
	bool failed = false;
	auto attempt = [&]( auto&& step )
	{
		try
		{
			step();
		}
		catch (const SQLException &ex)
		{
			postError("01002", ex);
			failed = true;
		}
		catch (const std::exception &ex)
		{
			postError("01002", ex);
			failed = true;
		}
	};

	// Commit the autocommit transaction, but retain it while a cursor is open: ending it
	// under the cursor makes closing it fail on Firebird 3. releaseObjects closes the cursor.
	if ( !lost )
		attempt( [&] { connection->commitAuto(); } );
	attempt( [&] { releaseObjects(); } );
	connection = NULL;
	connected = false;

	return failed ? SQL_SUCCESS_WITH_INFO : sqlSuccess();
}

SQLRETURN OdbcConnection::sqlGetInfo( SQLUSMALLINT type, SQLPOINTER ptr, SQLSMALLINT maxLength, SQLSMALLINT * actualLength )
{
	clearErrors();

#ifdef DEBUG
	char temp [256];
#endif
	int slot = INFO_SLOT (type);
	InfoItem *item = infoItems + slot;
	int n;

	if ( slot < 0 || slot >= INFO_SLOTS || item->type == infoNone )
		return sqlReturn (SQL_ERROR, "HY096", "Information type out of range");

	const char *string = item->value;
	uintptr_t value = (uintptr_t) item->value;
	DatabaseMetaData *metaData = NULL;

	if (connection)
		metaData = connection->getMetaData();
	else
		switch (type)
		{
		case SQL_ODBC_VER:
		case SQL_DRIVER_ODBC_VER:
		case SQL_ODBC_API_CONFORMANCE:
		case SQL_ASYNC_DBC_FUNCTIONS:	// a driver manager may want to know these before connecting
		case SQL_ASYNC_NOTIFICATION:
			break;

		default:
			return sqlReturn (SQL_ERROR, "08003", "Connection does not exist");
		}

	switch (type)
	{
	case SQL_ASYNC_DBC_FUNCTIONS:
		value = fullAsync ? SQL_ASYNC_DBC_CAPABLE : SQL_ASYNC_DBC_NOT_CAPABLE;
		break;

	case SQL_ASYNC_NOTIFICATION:
		value = fullAsync ? SQL_ASYNC_NOTIFICATION_CAPABLE : SQL_ASYNC_NOTIFICATION_NOT_CAPABLE;
		break;

	case SQL_FBGETPAGEDB:
	case SQL_FBGETWALDB:
	case SQL_FBGETSTATINFODB:
		if ( !ptr )
			return sqlReturn( SQL_ERROR, "HY009", "Invalid use of null pointer" );
		break;
	}

	switch (type)
	{
	case SQL_FBGETPAGEDB:
		metaData->getSqlStrPageSizeBd(ptr,maxLength,actualLength);
		return SQL_SUCCESS;

	case SQL_FBGETWALDB:
		metaData->getSqlStrWalInfoBd(ptr,maxLength,actualLength);
		return SQL_SUCCESS;

	case SQL_FBGETSTATINFODB:
		metaData->getStrStatInfoBd(ptr,maxLength,actualLength);
		return SQL_SUCCESS;

	case SQL_CURSOR_COMMIT_BEHAVIOR:
		if (metaData->supportsOpenCursorsAcrossCommit())
			value = SQL_CB_PRESERVE;
		else if (metaData->supportsOpenStatementsAcrossCommit())
			value = SQL_CB_CLOSE;
		else
			value = SQL_CB_DELETE;
		break;

	case SQL_CURSOR_ROLLBACK_BEHAVIOR:
		if (metaData->supportsOpenCursorsAcrossRollback())
			value = SQL_CB_PRESERVE;
		else if (metaData->supportsOpenStatementsAcrossRollback())
			value = SQL_CB_CLOSE;
		else
			value = SQL_CB_DELETE;
		break;

	case SQL_IDENTIFIER_QUOTE_CHAR:
		string = metaData->getIdentifierQuoteString();
		break;

	case SQL_DATABASE_NAME:
		string = databaseName;
		break;

	case SQL_CATALOG_LOCATION:
		value = (metaData->isCatalogAtStart()) ? SQL_CL_START : SQL_CL_END;
		break;

	case SQL_CORRELATION_NAME:
		value = (metaData->supportsTableCorrelationNames()) ? SQL_CN_ANY : SQL_CN_NONE;
		break;

	case SQL_COLUMN_ALIAS:
		string = (metaData->supportsColumnAliasing()) ? "Y" : "N";
		break;

	case SQL_CATALOG_NAME:
		string = metaData->getCatalogTerm();
		string = (string [0]) ? "Y" : "N";
		break;

	case SQL_CATALOG_TERM:
		string = metaData->getCatalogTerm();
		break;

	case SQL_CATALOG_NAME_SEPARATOR:
		string = metaData->getCatalogSeparator();
		break;

	case SQL_CATALOG_USAGE:
		if (metaData->supportsCatalogsInDataManipulation())
			value |= SQL_CU_DML_STATEMENTS;
		if (metaData->supportsCatalogsInTableDefinitions())
			value |= SQL_CU_TABLE_DEFINITION;
		if (metaData->supportsCatalogsInIndexDefinitions())
			value |= SQL_CU_INDEX_DEFINITION;
		if (metaData->supportsCatalogsInPrivilegeDefinitions())
			value |= SQL_CU_PRIVILEGE_DEFINITION;
		if (metaData->supportsCatalogsInProcedureCalls())
			value |= SQL_CU_PROCEDURE_INVOCATION;
		break;

	case SQL_SCHEMA_USAGE:
		if (metaData->supportsSchemasInDataManipulation())
			value |= SQL_SU_DML_STATEMENTS;
		if (metaData->supportsSchemasInProcedureCalls())
			value |= SQL_SU_PROCEDURE_INVOCATION;
		if (metaData->supportsSchemasInTableDefinitions())
			value |= SQL_SU_TABLE_DEFINITION;
		if (metaData->supportsSchemasInIndexDefinitions())
			value |= SQL_SU_INDEX_DEFINITION;
		if (metaData->supportsSchemasInPrivilegeDefinitions())
			value |= SQL_SU_PRIVILEGE_DEFINITION;
		break;

	case SQL_SERVER_NAME:
		if ( databaseServerName.IsEmpty() )
			databaseServerName = metaData->getDatabaseServerName();
		string = databaseServerName;
		break;

	case SQL_DATA_SOURCE_NAME:
		string = dsn;
		break;

	case SQL_DATA_SOURCE_READ_ONLY:
		string = (metaData->isReadOnly()) ? "Y" : "N";
		break;

	case SQL_DBMS_NAME:
		string = metaData->getDatabaseProductName();
		break;

	case SQL_DBMS_VER:
		string = metaData->getDatabaseProductVersion();
		break;

	case SQL_DEFAULT_TXN_ISOLATION:
		value = metaData->getDefaultTransactionIsolation();
		break;

	case SQL_DESCRIBE_PARAMETER:
		string = (metaData->supportsStatementMetaData()) ? "Y" : "N";
		break;

	case SQL_DRIVER_HDBC:
		value = (uintptr_t) this;
		break;

	case SQL_DRIVER_HENV:
		value = (uintptr_t) env;
		break;

	case SQL_USER_NAME:
		string = account;
		break;

	case SQL_SCHEMA_TERM:
		string = metaData->getSchemaTerm();
		break;

	case SQL_SQL_CONFORMANCE:
		{
			if ( metaData->supportsANSI92EntryLevelSQL() )
				value = SQL_SC_SQL92_ENTRY;	// Entry level SQL-92 compliant.
			if ( metaData->supportsANSI92IntermediateSQL() )
				value = SQL_SC_SQL92_INTERMEDIATE; // Intermediate level SQL-92 compliant.
			if ( metaData->supportsANSI92FullSQL() )
				value = SQL_SC_SQL92_FULL; // Full level SQL-92 compliant.
		}
		break;

	case SQL_ODBC_SQL_CONFORMANCE:
		{
			if ( metaData->supportsMinimumSQLGrammar() )
				value = SQL_OSC_MINIMUM;
			if ( metaData->supportsCoreSQLGrammar() )
				value = SQL_OSC_CORE;
			if ( metaData->supportsExtendedSQLGrammar() )
				value = SQL_OSC_EXTENDED;
		}
		break;

	case SQL_KEYWORDS:
		string = metaData->getSQLKeywords();
		break;

	case SQL_SPECIAL_CHARACTERS:
		string = metaData->getExtraNameCharacters();
		break;

	case SQL_LIKE_ESCAPE_CLAUSE:
		string = metaData->supportsLikeEscapeClause() ? "Y" : "N";
		break;

	case SQL_TXN_ISOLATION_OPTION:
		for (n = SQL_TXN_READ_UNCOMMITTED; n <= SQL_TXN_SERIALIZABLE; n *= 2)
			if (metaData->supportsTransactionIsolationLevel (n))
				value |= n;
		break;

	case SQL_MAX_DRIVER_CONNECTIONS:
		value = metaData->getMaxConnections();
		break;

	case SQL_MAX_COLUMN_NAME_LEN:
		value = metaData->getMaxColumnNameLength();
		break;

	case SQL_MAX_TABLE_NAME_LEN:
		value = metaData->getMaxTableNameLength();
		break;

	case SQL_MAX_CURSOR_NAME_LEN:
		value = metaData->getMaxCursorNameLength();
		break;

	case SQL_MAX_USER_NAME_LEN:
		value = metaData->getMaxUserNameLength();
		break;

	case SQL_MAX_COLUMNS_IN_INDEX:
		value = metaData->getMaxColumnsInIndex();
		break;

	case SQL_MAX_COLUMNS_IN_TABLE:
		value = metaData->getMaxColumnsInTable();
		break;

	case SQL_MAX_INDEX_SIZE:
		value = metaData->getMaxIndexLength();
		break;

	case SQL_MAX_SCHEMA_NAME_LEN:
		value = metaData->getMaxSchemaNameLength();
		break;

	case SQL_MAX_CATALOG_NAME_LEN:
		value = metaData->getMaxCatalogNameLength();
		break;

	case SQL_MAX_ROW_SIZE:
		value = metaData->getMaxRowSize();
		break;

	case SQL_MAX_ROW_SIZE_INCLUDES_LONG:
		string = metaData->doesMaxRowSizeIncludeBlobs() ? "Y" : "N";
		break;

	case SQL_MAX_TABLES_IN_SELECT:
		value = metaData->getMaxTablesInSelect();
		break;

	case SQL_GROUP_BY:
		if ( metaData->supportsGroupBy() )
			value = SQL_GB_GROUP_BY_CONTAINS_SELECT;
		else
			value = SQL_GB_NOT_SUPPORTED;
		break;

	case SQL_SEARCH_PATTERN_ESCAPE:
		if ( metaData->supportsLikeEscapeClause() )
			string = metaData->getSearchStringEscape();
		else
			string = "";
			break;

	case SQL_PROCEDURES:
		string = metaData->supportsStoredProcedures() ? "Y" : "N";
		break;

	case SQL_MAX_PROCEDURE_NAME_LEN:
		value = metaData->getMaxProcedureNameLength();
		break;

	case SQL_SUBQUERIES:
		{
			if ( metaData->supportsSubqueriesInComparisons() )
				value |= SQL_SQ_COMPARISON;
			if ( metaData->supportsSubqueriesInExists() )
				value |= SQL_SQ_EXISTS;
			if ( metaData->supportsSubqueriesInIns() )
				value |= SQL_SQ_IN;
			if ( metaData->supportsSubqueriesInQuantifieds() )
				value |= SQL_SQ_QUANTIFIED;
			if ( metaData->supportsCorrelatedSubqueries() )
				value |= SQL_SQ_CORRELATED_SUBQUERIES;
		}
		break;

	case SQL_UNION:
		{
			if ( metaData->supportsUnion() )
				value |= SQL_U_UNION;
			if ( metaData->supportsUnionAll() )
				value |= SQL_U_UNION_ALL;
		}
		break;

	case SQL_EXPRESSIONS_IN_ORDERBY:
		string = metaData->supportsExpressionsInOrderBy() ? "Y" : "N";
		break;

	case SQL_ORDER_BY_COLUMNS_IN_SELECT:
		string = metaData->supportsOrderByUnrelated() ? "Y" : "N";
		break;

	case SQL_IDENTIFIER_CASE:
		if (metaData->storesUpperCaseIdentifiers())
			value = SQL_IC_UPPER;
		else if (metaData->storesLowerCaseIdentifiers())
			value = SQL_IC_LOWER;
		else if (metaData->storesMixedCaseIdentifiers())
			value = SQL_IC_MIXED;
		else
			value = SQL_IC_SENSITIVE;
		break;

	case SQL_QUOTED_IDENTIFIER_CASE:
		if (metaData->storesUpperCaseQuotedIdentifiers())
			value = SQL_IC_UPPER;
		else if (metaData->storesLowerCaseQuotedIdentifiers())
			value = SQL_IC_LOWER;
		else if (metaData->storesMixedCaseQuotedIdentifiers())
			value = SQL_IC_MIXED;
		else
			value = SQL_IC_SENSITIVE;
		break;

	case SQL_NON_NULLABLE_COLUMNS:
		if(metaData->supportsNonNullableColumns())
			value = SQL_NNC_NON_NULL;
		break;

	case SQL_NULL_COLLATION:
		value = 0;
		if(metaData->nullsAreSortedHigh())
			value |= SQL_NC_HIGH;
		if(metaData->nullsAreSortedLow())
			value |= SQL_NC_LOW;
		if(metaData->nullsAreSortedAtStart())
			value |= SQL_NC_START;
		if(metaData->nullsAreSortedAtEnd())
			value |= SQL_NC_END;
		break;

	case SQL_PROCEDURE_TERM:
		string = metaData->getProcedureTerm();
		break;
	}

	switch (item->type)
	{
	case infoString:
#ifdef DEBUG
		sprintf (temp, "  %s (string) %.128s\n", item->name, string);
		OutputDebugString (temp);
#endif
		return (setString (string, (SQLCHAR*) ptr, maxLength, actualLength)) ?
		       SQL_SUCCESS_WITH_INFO : SQL_SUCCESS;

	case infoShort:
#ifdef DEBUG
		sprintf (temp, "  %s (short) %d\n", item->name, value);
		OutputDebugString (temp);
#endif
		if (ptr)
			*((SQLUSMALLINT*) ptr) = (SQLUSMALLINT) value;
		if (actualLength)
			*actualLength = sizeof (SQLUSMALLINT);
		break;

	case infoLong:
#ifdef DEBUG
		sprintf (temp, "  %s (int) %d\n", item->name, value);
		OutputDebugString (temp);
#endif
		// The length of the buffer counts only for text
		if (ptr)
			*((SQLUINTEGER*) ptr) = value;
		if (actualLength)
			*actualLength = sizeof (SQLUINTEGER);
		break;

	case infoUnsupported:
#ifdef DEBUG
		sprintf (temp, "  %s (string) %s\n", item->name, "*unsupported*");
		OutputDebugString (temp);
#endif
		if (ptr)
			*((SQLUINTEGER*) ptr) = value;
		break;
	}

	return sqlSuccess();
}

SQLRETURN OdbcConnection::allocHandle(int handleType, SQLHANDLE * outputHandle)
{
	clearErrors();
	if ( handleType == SQL_HANDLE_DESC )
	{
		OdbcDesc * desc = allocDescriptor(odtApplication);
		desc->headAllocType = SQL_DESC_ALLOC_USER;
		*outputHandle = desc;
		return sqlSuccess();
	}
	else if (handleType == SQL_HANDLE_STMT)
	{
		*outputHandle = SQL_NULL_HDBC;
		if ( !connection )
			return sqlReturn( SQL_ERROR, "08003", "Connection does not exist" );

		OdbcStatement *statement = new OdbcStatement (this, statementNumber++);
		statement->next = statements;
		statements = statement;
		*outputHandle = (SQLHANDLE)statement;

		return sqlSuccess();
	}

	return sqlReturn (SQL_ERROR, "HY000", "General Error");
}

DatabaseMetaData* OdbcConnection::getMetaData()
{
	return connection->getMetaData();
}

void OdbcConnection::Lock()
{
	mutex.lock();
}

void OdbcConnection::UnLock()
{
	mutex.release();
}

SQLRETURN OdbcConnection::sqlConnect(const SQLCHAR *dataSetName, int dsnLength, SQLCHAR *uid, int uidLength, SQLCHAR * passwd, int passwdLength)
{
	clearErrors();

	if (connected)
		return sqlReturn (SQL_ERROR, "08002", "Connection name is use");

	auto toString = []( const SQLCHAR *string, int length )
	{
		if ( !string )
			return JString( "", 0 );
		return length < 0 ? JString( (const char*)string ) : JString( (const char*)string, length );
	};

	resetConnectParameters();
	dsn = toString( dataSetName, dsnLength );
	account = toString( uid, uidLength );
	password = toString( passwd, passwdLength );
	expandConnectParameters();
	SQLRETURN ret = connect (jdbcDriver, databaseName, account, password, role, charset);

	if (ret != SQL_SUCCESS)
		return ret;

	if ( levelBrowseConnect )
		levelBrowseConnect = 0;

	return sqlSuccess();
}

SQLRETURN OdbcConnection::connect(const char *sharedLibrary, const char * databaseName, const char * account, const char * password, const char * role, const char * charset)
{
	Properties *properties = NULL;

	// Shared rollback for both catch handlers below. `connection` may be
	// NULL if createConnection() itself threw before assignment, so it has
	// to be checked before close(). env->envShare always points to the global
	// environmentShare and is cleaned up by connectionClosed() when the last
	// connection is freed, so it is intentionally left untouched here: another
	// connection on the same environment may still be using it.
	auto rollbackPartialConnect = [&]() {
		if ( properties )
			properties->release();
		if ( connection )
		{
			connection->close();
			connection = NULL;
		}
	};

	try
	{
		connection = createConnection();

		if ( getDriverBuildKey() != connection->getDriverBuildKey() )
		{
			connection->close();
			connection = NULL;

			JString text;
			text.Format( " Unable to load %s Library : can't find ver. %s ", sharedLibrary, DRIVER_VERSION );
			return sqlReturn( SQL_ERROR, "HY000", text );
		}

		properties = connection->allocProperties();
		if (account)
			properties->putValue ("user", account);
		if (password)
			properties->putValue ("password", password);
		if (role)
			properties->putValue ("role", role);
		if (charset)
			properties->putValue ("charset", charset);
		if (client)
			properties->putValue ("client", client);
		if (dsn)
			properties->putValue ("dsn", dsn);

		properties->putValue ("dialect", dialect3 ? "3" : "1");

		properties->putValue ("quoted", quotedIdentifier ? "Y" : "N");
		properties->putValue ("sensitive", sensitiveIdentifier ? "Y" : "N");
		properties->putValue ("autoQuoted", autoQuotedIdentifier ? "Y" : "N");

		properties->putValue ("databaseAccess",
								databaseAccess == CREATE_DB ? "1" 
								: databaseAccess == DROP_DB ? "2" 
								: "0");

		if (useSchemaIdentifier)
			properties->putValue ("useSchema", useSchemaIdentifier);

		if (useLockTimeoutWaitTransactions)
			properties->putValue ("useLockTimeout", useLockTimeoutWaitTransactions);

		if (pageSize)
			properties->putValue ("pagesize", pageSize);

		if (connectionTimeout)
		{
			char buffer[256];
			sprintf (buffer, "%d", connectionTimeout);
			properties->putValue ("timeout", buffer);
		}

		properties->putValue("EnableCompatBind", enableCompatBind ? "Y" : "N");

		if (enableCompatBind && setCompatBindStr)
			properties->putValue("SetCompatBind", setCompatBindStr);

		properties->putValue("EnableWireCompression", enableWireCompression ? "Y" : "N");
		properties->putValue("ColumnCharset", columnCharset ? "Y" : "N");

		connection->openDatabase (databaseName, properties);
		properties->release();
		properties = NULL;

		{
			SafeEnvThread lock( env );
			env->envShare = connection->getEnvironmentShare();
		}

		// Next two lines added by CA
		connection->setAutoCommit( autoCommit );
		connection->setTransactionIsolation( transactionIsolation );
		connection->setExtInitTransaction( optTpb );
		connection->setUseAppOdbcVersion( env->useAppOdbcVersion );
		charsetCode = connection->getConnectionCharsetCode();
		codec = WideCodec( charsetCode, columnCharset );

		if ( databaseAccess != DROP_DB )
			connection->executeSettings( connSettings );
	}
	catch (const SQLException &ex)
	{
		rollbackPartialConnect();
		postError( "08004", ex );	// or 28000, 08001 and others if it is known better
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		rollbackPartialConnect();
		return sqlReturn( SQL_ERROR, "08004", ex.what(), 0 );
	}

	connected = true;

	return SQL_SUCCESS;
}

SQLRETURN OdbcConnection::sqlEndTran(int operation)
{
	clearErrors();

	if ( operation != SQL_COMMIT && operation != SQL_ROLLBACK )
		return sqlReturn( SQL_ERROR, "HY012", "Invalid transaction operation code" );

	if (connection)
		try
		{
			switch (operation)
			{
			case SQL_COMMIT:
				connection->commitAuto();
				break;

			case SQL_ROLLBACK:
				connection->rollbackAuto();
			}
		}
		catch (const SQLException &ex)
		{
			postError ("S1000", ex);
			return SQL_ERROR;
		}
		catch (const std::exception &ex)
		{
			postError ("S1000", ex);
			return SQL_ERROR;
		}

	return sqlSuccess();
}

SQLRETURN OdbcConnection::sqlExecuteCreateDatabase(const char * sqlString)
{
	clearErrors();

	try
	{
		connection->sqlExecuteCreateDatabase( sqlString );
	}
	catch (const SQLException &ex)
	{
		postError( "HY000", ex );
		return SQL_ERROR;
	}
	catch (const std::exception &ex)
	{
		postError( "HY000", ex );
		return SQL_ERROR;
	}

	return sqlSuccess();
}

void OdbcConnection::statementDeleted(OdbcStatement * statement)
{
	for (OdbcObject **ptr = (OdbcObject**) &statements; *ptr; ptr =&((*ptr)->next))
		if (*ptr == statement)
		{
			*ptr = statement->next;
			break;
		}
}

void OdbcConnection::expandConnectParameters()
{
	if (!dsn.IsEmpty())
	{
		JString options;

		if (description.IsEmpty())
			description = readAttribute (SETUP_DESCRIPTION);

		if (!(defOptions & DEF_COMPATMODE))
		{
			options = readAttribute(SETUP_ENABLE_COMPAT_BIND);

			if (*(const char*)options == 'N')
				enableCompatBind = false;
		}

		if (setCompatBindStr.IsEmpty())
			setCompatBindStr = readAttribute (SETUP_SET_COMPAT_BIND);

		if (connSettings.IsEmpty())
			connSettings = readAttribute (SETUP_CONN_SETTINGS);

		if (!(defOptions & DEF_WIRECOMPRESSION))
		{
			options = readAttribute(SETUP_ENABLE_WIRECOMPRESSION);

			if (*(const char*)options == 'Y')
				enableWireCompression = true;
		}

		if ( !(defOptions & DEF_COLUMNCHARSET) )
		{
			options = readAttribute( SETUP_COLUMN_CHARSET );
			columnCharset = *(const char*)options == 'Y';
		}

		if (databaseName.IsEmpty())
			databaseName = readAttribute (SETUP_DBNAME);

		if (client.IsEmpty())
			client = readAttribute (SETUP_CLIENT);

		if (account.IsEmpty())
			account = readAttribute (SETUP_USER);

		if (password.IsEmpty())
		{
			JString pass = readAttribute (SETUP_PASSWORD);
			if ( pass.length() > 40 )
			{
				JString decoded;
				char *buffer = decoded.getBuffer( pass.length() / 2 );
				CSecurityPassword security;
				if ( security.decode( (const char *)pass, buffer, pass.length() / 2 + 1 ) )
					password = buffer;
				else
					password = pass;
			}
			else
				password = pass;
		}

		if (jdbcDriver.IsEmpty())
			jdbcDriver = readAttribute (SETUP_JDBC_DRIVER);

		if (role.IsEmpty())
			role = readAttribute(SETUP_ROLE);

		if (charset.IsEmpty())
			charset = readAttribute(SETUP_CHARSET);

		if ( !(defOptions & DEF_READONLY_TPB) )
		{
			options = readAttribute(SETUP_READONLY_TPB);

			if(*(const char *)options == 'Y')
				optTpb |=TRA_ro;
		}

		if ( !(defOptions & DEF_NOWAIT_TPB) )
		{
			options = readAttribute(SETUP_NOWAIT_TPB);

			if(*(const char *)options == 'Y')
				optTpb |=TRA_nw;
		}

		if ( !(defOptions & DEF_DIALECT) )
		{
			options = readAttribute(SETUP_DIALECT);

			if(*(const char *)options == '1')
				dialect3 = false;
		}

		if (useSchemaIdentifier.IsEmpty())
			useSchemaIdentifier = readAttribute(SETUP_USESCHEMA);

		if (useLockTimeoutWaitTransactions.IsEmpty())
			useLockTimeoutWaitTransactions = readAttribute(SETUP_LOCKTIMEOUT);

		if ( !(defOptions & DEF_SAFETHREAD) )
		{
			options = readAttribute(SETUP_SAFETHREAD);

			if(*(const char *)options == 'N')
				safeThread = false;
		}

		if ( !(defOptions & DEF_QUOTED) )
		{
			options = readAttribute(SETUP_QUOTED);

			if(*(const char *)options == 'N')
				quotedIdentifier = false;
		}

		if ( !(defOptions & DEF_SENSITIVE) )
		{
			options = readAttribute(SETUP_SENSITIVE);

			if(*(const char *)options == 'Y')
				sensitiveIdentifier = true;
		}

		if ( !(defOptions & DEF_AUTOQUOTED) )
		{
			options = readAttribute(SETUP_AUTOQUOTED);

			if(*(const char *)options == 'Y')
				autoQuotedIdentifier = true;
		}
	}
	else if (!filedsn.IsEmpty())
	{
		JString options;

		if (description.IsEmpty())
			description = readAttributeFileDSN (SETUP_DESCRIPTION);

		if (!(defOptions & DEF_COMPATMODE))
		{
			options = readAttributeFileDSN (SETUP_ENABLE_COMPAT_BIND);

			if (*(const char*)options == 'N')
				enableCompatBind = false;
		}

		if (setCompatBindStr.IsEmpty())
			setCompatBindStr = readAttributeFileDSN (SETUP_SET_COMPAT_BIND);

		if (connSettings.IsEmpty())
			connSettings = readAttributeFileDSN (SETUP_CONN_SETTINGS);

		if (!(defOptions & DEF_WIRECOMPRESSION))
		{
			options = readAttributeFileDSN(SETUP_ENABLE_WIRECOMPRESSION);

			if (*(const char*)options == 'Y')
				enableWireCompression = true;
		}

		if ( !(defOptions & DEF_COLUMNCHARSET) )
		{
			options = readAttributeFileDSN( SETUP_COLUMN_CHARSET );
			columnCharset = *(const char*)options == 'Y';
		}

		if (databaseName.IsEmpty())
			databaseName = readAttributeFileDSN (SETUP_DBNAME);

		if (client.IsEmpty())
			client = readAttributeFileDSN (SETUP_CLIENT);

		if (account.IsEmpty())
			account = readAttributeFileDSN (SETUP_USER);

		if (password.IsEmpty())
		{
			JString pass = readAttributeFileDSN (SETUP_PASSWORD);
			if ( pass.length() > 40 )
			{
				JString decoded;
				char *buffer = decoded.getBuffer( pass.length() / 2 );
				CSecurityPassword security;
				if ( security.decode( (const char *)pass, buffer, pass.length() / 2 + 1 ) )
					password = buffer;
				else
					password = pass;
			}
			else
				password = pass;
		}

		if (jdbcDriver.IsEmpty())
			jdbcDriver = readAttributeFileDSN (SETUP_JDBC_DRIVER);

		if (role.IsEmpty())
			role = readAttributeFileDSN (SETUP_ROLE);

		if (charset.IsEmpty())
			charset = readAttributeFileDSN (SETUP_CHARSET);

		if ( !(defOptions & DEF_READONLY_TPB) )
		{
			options = readAttributeFileDSN (SETUP_READONLY_TPB);

			if(*(const char *)options == 'Y')
				optTpb |=TRA_ro;
		}

		if ( !(defOptions & DEF_NOWAIT_TPB) )
		{
			options = readAttributeFileDSN (SETUP_NOWAIT_TPB);

			if(*(const char *)options == 'Y')
				optTpb |=TRA_nw;
		}

		if ( !(defOptions & DEF_DIALECT) )
		{
			options = readAttributeFileDSN (SETUP_DIALECT);

			if(*(const char *)options == '1')
				dialect3 = false;
		}

		if (useSchemaIdentifier.IsEmpty())
			useSchemaIdentifier = readAttributeFileDSN (SETUP_USESCHEMA);

		if (useLockTimeoutWaitTransactions.IsEmpty())
			useLockTimeoutWaitTransactions = readAttributeFileDSN (SETUP_LOCKTIMEOUT);

		if ( !(defOptions & DEF_SAFETHREAD) )
		{
			options = readAttribute(SETUP_SAFETHREAD);

			if(*(const char *)options == 'N')
				safeThread = false;
		}

		if ( !(defOptions & DEF_QUOTED) )
		{
			options = readAttributeFileDSN (SETUP_QUOTED);

			if(*(const char *)options == 'N')
				quotedIdentifier = false;
		}

		if ( !(defOptions & DEF_SENSITIVE) )
		{
			options = readAttribute(SETUP_SENSITIVE);

			if(*(const char *)options == 'Y')
				sensitiveIdentifier = true;
		}

		if ( !(defOptions & DEF_AUTOQUOTED) )
		{
			options = readAttribute(SETUP_AUTOQUOTED);

			if(*(const char *)options == 'Y')
				autoQuotedIdentifier = true;
		}

		if (dsn.IsEmpty())
		{
			dsn = readAttributeFileDSN (SETUP_DSN);
			if (!dsn.IsEmpty())
				expandConnectParameters();
		}
	}

	if (jdbcDriver.IsEmpty())
		jdbcDriver = DEFAULT_DRIVER;
}

void OdbcConnection::saveConnectParameters()
{
	writeAttributeFileDSN (SETUP_DRIVER, DRIVER_FULL_NAME);
	writeAttributeFileDSN (SETUP_DESCRIPTION, description);
	writeAttributeFileDSN (SETUP_DBNAME, databaseName);
	writeAttributeFileDSN (SETUP_CLIENT, client);
	writeAttributeFileDSN (SETUP_USER, account);
	writeAttributeFileDSN (SETUP_ROLE, role);
	writeAttributeFileDSN (SETUP_CHARSET, charset);
	writeAttributeFileDSN (SETUP_JDBC_DRIVER, jdbcDriver);
	writeAttributeFileDSN (SETUP_READONLY_TPB, (optTpb & TRA_ro) ? "Y" : "N");
	writeAttributeFileDSN (SETUP_NOWAIT_TPB, (optTpb & TRA_nw) ? "Y" : "N");
	writeAttributeFileDSN (SETUP_DIALECT, dialect3 ? "3" : "1");
	writeAttributeFileDSN (SETUP_QUOTED, quotedIdentifier ? "Y" : "N");
	writeAttributeFileDSN (SETUP_SENSITIVE, sensitiveIdentifier ? "Y" : "N");
	writeAttributeFileDSN (SETUP_AUTOQUOTED, autoQuotedIdentifier ? "Y" : "N");
	writeAttributeFileDSN (SETUP_USESCHEMA, useSchemaIdentifier);
	writeAttributeFileDSN (SETUP_LOCKTIMEOUT, useLockTimeoutWaitTransactions);
	writeAttributeFileDSN (SETUP_SAFETHREAD, safeThread ? "Y" : "N");
	writeAttributeFileDSN (SETUP_ENABLE_COMPAT_BIND, enableCompatBind ? "Y" : "N");
	writeAttributeFileDSN (SETUP_SET_COMPAT_BIND, setCompatBindStr);
	writeAttributeFileDSN (SETUP_CONN_SETTINGS, connSettings);
	writeAttributeFileDSN (SETUP_ENABLE_WIRECOMPRESSION, enableWireCompression ? "Y" : "N");
	writeAttributeFileDSN (SETUP_COLUMN_CHARSET, columnCharset ? "Y" : "N");

	int size = (40 + (int)strlen( password )) * 2 + 1;
	JString encoded;
	char *buffer = encoded.getBuffer( size - 1 );
	CSecurityPassword security;
	if ( security.encode( password, buffer, size ) )
		writeAttributeFileDSN (SETUP_PASSWORD, buffer);
}

OdbcDesc* OdbcConnection::allocDescriptor(OdbcDescType type)
{
	OdbcDesc *descriptor = new OdbcDesc (type, this);
	descriptor->next = descriptors;
	descriptors = descriptor;

	return descriptor;
}

// The bindings of the statements that use the descriptor have to be made again
void OdbcConnection::descriptorChanged(OdbcDesc * descriptor)
{
	for (OdbcStatement *statement = statements; statement; statement = (OdbcStatement*)statement->next)
		statement->descriptorChanged( descriptor );
}

// True if a statement waits for the data of parameters that the descriptor binds
bool OdbcConnection::isDescriptorBusy(OdbcDesc * descriptor)
{
	for (OdbcStatement *statement = statements; statement; statement = (OdbcStatement*)statement->next)
		if ( statement->isWaitingForDataOf( descriptor ) )
			return true;
	return false;
}

void OdbcConnection::descriptorDeleted(OdbcDesc * descriptor)
{
	if ( descriptor->headAllocType == SQL_DESC_ALLOC_USER )
		for (OdbcStatement *statement = statements; statement; statement = (OdbcStatement*)statement->next)
			statement->descriptorFreed( descriptor );

	for (OdbcDesc **ptr = &descriptors; *ptr; ptr = (OdbcDesc**)&(*ptr)->next)
		if (*ptr == descriptor)
		{
			*ptr = (OdbcDesc*) descriptor->next;
			break;
		}
}

SQLRETURN OdbcConnection::sqlGetConnectAttr(int attribute, SQLPOINTER ptr, int bufferLength, SQLINTEGER *lengthPtr)
{
	clearErrors();
	int value;
	const char *string = NULL;

	switch (attribute)
	{
	case SQL_ATTR_ASYNC_ENABLE:
		value = asyncEnabled ? SQL_ASYNC_ENABLE_ON : SQL_ASYNC_ENABLE_OFF;
		break;

	case SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE:
		value = asyncCall.enabled ? SQL_ASYNC_DBC_ENABLE_ON : SQL_ASYNC_DBC_ENABLE_OFF;
		break;

	case SQL_ATTR_LOGIN_TIMEOUT:
		value = loginTimeout;
		break;

	case SQL_ATTR_CONNECTION_TIMEOUT:
		value = requestTimeout;
		break;

	case SQL_ATTR_ACCESS_MODE:			//   101		
		value = accessMode;
		break;

	case SQL_TXN_ISOLATION:			//   108
		if ( connection )
			value = connection->getTransactionIsolation();
		else
			value = transactionIsolation;
		break;

	case SQL_AUTOCOMMIT:			//   102
		value = (autoCommit) ? SQL_AUTOCOMMIT_ON : SQL_AUTOCOMMIT_OFF;
		break;

	case SQL_ATTR_ODBC_CURSORS: // SQL_ODBC_CURSORS   110
		value = cursors;
		break;

	case SQL_ATTR_CONNECTION_DEAD:
		value = connection ? (connection->ping() ? SQL_CD_FALSE : SQL_CD_TRUE) : SQL_CD_TRUE;
		break;

	case SQL_ATTR_AUTO_IPD:			// 10001
		value = SQL_TRUE;
		break;

	case SQL_ATTR_CURRENT_CATALOG:
		string = databaseName;
		break;

	default:
		if ( !isOdbcConnectAttr( attribute ) )
			return sqlReturn( SQL_ERROR, "HY092", "Invalid attribute/option identifier" );

		return sqlReturn (SQL_ERROR, "HYC00", "Optional feature not implemented");
	}

	if (string)
		return returnStringInfo (ptr, bufferLength, lengthPtr, string);

	if (ptr)
		*(int*) ptr = value;

	if (lengthPtr)
		*lengthPtr = sizeof (int);

	return sqlSuccess();
}

void OdbcConnection::initUserEvents( PODBC_EVENTS_BLOCK_INFO infoEvents )
{
	try
	{
		PropertiesEvents *propertiesEvents = connection->allocPropertiesEvents();
		PODBC_EVENT_INFO nextNameEvent = infoEvents->events;

		for ( int i = 0; i < infoEvents->count; i++, nextNameEvent++ )
		{
			propertiesEvents->putNameEvent( nextNameEvent->nameEvent );
			nextNameEvent->countEvents = ~0lu;
			nextNameEvent->changed = false;
		}

		userEvents = connection->prepareUserEvents( propertiesEvents, infoEvents->lpAstProc );
		propertiesEvents->release();

		userEventsInterfase = new ODBC_USER_EVENTS_INTERFASE;
		userEventsInterfase->userData = infoEvents->userData;
		userEventsInterfase->hdbc = infoEvents->hdbc;
		userEventsInterfase->events = infoEvents->events;
		userEventsInterfase->count = infoEvents->count;
	}
	catch (const SQLException &ex)
	{
		postError( "HY000", ex );
	}
	catch (const std::exception &ex)
	{
		postError( "HY000", ex );
	}
}

void OdbcConnection::updateResultEvents( char *updated )
{
	try
	{
		userEvents->updateResultEvents( updated );

		PODBC_EVENT_INFO nextNameEvent = userEventsInterfase->events;

		for ( int i = 0; i < userEventsInterfase->count; i++, nextNameEvent++ )
		{
			nextNameEvent->countEvents = userEvents->getCountEvents( i );
			nextNameEvent->changed = userEvents->isChanged( i );
		}
	}
	catch (const SQLException &ex)
	{
		postError( "HY000", ex );
	}
	catch (const std::exception &ex)
	{
		postError( "HY000", ex );
	}
}

void OdbcConnection::requeueEvents()
{
	try
	{
		userEvents->queEvents( userEventsInterfase );
	}
	catch (const SQLException &ex)
	{
		postError( "HY000", ex );
	}
	catch (const std::exception &ex)
	{
		postError( "HY000", ex );
	}
}

}; // end namespace OdbcJdbcLibrary
