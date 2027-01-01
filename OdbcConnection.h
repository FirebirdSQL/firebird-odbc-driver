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

// OdbcConnection.h: interface for the OdbcConnection class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(_ODBCCONNECTION_H_)
#define _ODBCCONNECTION_H_

#include <atomic>
#if defined(__GNUC__)
#include <inttypes.h>
#endif

#include "AsyncCall.h"
#include "OdbcDesc.h"
#include "IscDbc/JString.h"
#include "IscDbc/Mutex.h"
#include "OdbcUserEvents.h"

namespace OdbcJdbcLibrary {

class OdbcEnv;
class OdbcStatement;

// Size of a buffer for the output of getNativeSql(), which does not check it.
// An escape sequence grows by less than 64 bytes. Outside of these, the largest
// growth is that of TINYINT, to less than four times its length.
int nativeSqlBufferSize( const char *sql, int length );

class OdbcConnection : public OdbcObject  
{
	enum 
	{	
		DEF_READONLY_TPB = 1,
		DEF_NOWAIT_TPB = 2,
		DEF_DIALECT = 4,
		DEF_QUOTED = 8,
		DEF_SENSITIVE = 16,
		DEF_AUTOQUOTED = 32,
		DEF_SAFETHREAD = 64,
		DEF_COMPATMODE = 128,
		DEF_WIRECOMPRESSION = 256,
		DEF_COLUMNCHARSET = 512,
	};

public:
	SQLRETURN sqlGetConnectAttr (int attribute, SQLPOINTER ptr, int bufferLength, SQLINTEGER * lengthPtr);
	void descriptorDeleted (OdbcDesc* descriptor);
	void descriptorChanged(OdbcDesc * descriptor);
	bool isDescriptorBusy(OdbcDesc * descriptor);
	OdbcDesc* allocDescriptor(OdbcDescType type);
	void expandConnectParameters();
	void saveConnectParameters();
	void statementDeleted (OdbcStatement *statement);
	SQLRETURN sqlEndTran (int operation);
	SQLRETURN sqlExecuteCreateDatabase(const char * sqlString);
	SQLRETURN connect (const char *sharedLibrary, const char *databaseName, const char *account, const char *password, const char *role, const char *charset);
	SQLRETURN sqlConnect (const SQLCHAR *dsn, int dsnLength, SQLCHAR*UID,int uidLength,SQLCHAR*password,int passwordLength);
	DatabaseMetaData* getMetaData();
	virtual SQLRETURN allocHandle (int handleType, SQLHANDLE *outputHandle);
	SQLRETURN sqlGetInfo( SQLUSMALLINT type, SQLPOINTER ptr, SQLSMALLINT maxLength, SQLSMALLINT * actualLength );
	SQLRETURN sqlDisconnect();

	// While a statement or the connection itself executes asynchronously, most functions of
	// the connection are refused
	bool isBusy() const { return asyncCalls > 0 || asyncCall.isPending(); }
	SQLRETURN refuseBusy() { return asyncCall.busy.refuse(); }
	SQLRETURN cancelledCall( SQLUSMALLINT functionId, bool connecting );
	SQLRETURN sqlGetFunctions (SQLUSMALLINT functionId, SQLUSMALLINT *supportedPtr);
	JString readAttribute (const char *attribute);
	JString readAttributeFileDSN (const char * attribute);
	void writeAttributeFileDSN (const char * attribute, const char * value);
	SQLRETURN sqlDriverConnect (SQLHWND hWnd, 
						   const SQLCHAR *connectString, int connectStringLength, 
						   SQLCHAR *outConnectBuffer, int connectBufferLength, SQLSMALLINT *outStringLength, 
						   int driverCompletion);
	SQLRETURN sqlBrowseConnect(SQLCHAR * inConnectionString, SQLSMALLINT stringLength1, SQLCHAR * outConnectionString, SQLSMALLINT bufferLength, SQLSMALLINT * stringLength2Ptr);
	SQLRETURN sqlNativeSql(SQLCHAR * inStatementText, SQLINTEGER textLength1,	SQLCHAR * outStatementText, SQLINTEGER bufferLength, SQLINTEGER * textLength2Ptr);
	SQLRETURN sqlSetConnectAttr( SQLINTEGER attribute, SQLPOINTER value, SQLINTEGER stringLength );
	virtual OdbcConnection* getConnection();
	virtual OdbcObjectType getType();

	void initUserEvents( PODBC_EVENTS_BLOCK_INFO infoEvents );
	void updateResultEvents( char *updated );
	void requeueEvents();
	void releaseObjects();
	void freeClosedObjects();

	OdbcConnection(OdbcEnv *parent);
	~OdbcConnection();

	void Lock();
	void UnLock();
	void resetConnectParameters();
	SQLRETURN resetConnection();

#ifdef _WINDOWS
#if _MSC_VER > 1000

public:
	// realised into TransactionResourceAsync.cpp
	bool IsInstalledMsTdsInterface();
	bool enlistTransaction( SQLPOINTER globalTransaction );

#endif // _MSC_VER > 1000
#endif // _WINDOWS

public:

	OdbcEnv		*env;
	Connection	*connection;
	OdbcStatement*	statements;
	OdbcDesc*	descriptors;
	// Handles freed by the last SQLDisconnect
	OdbcStatement*	closedStatements = NULL;
	OdbcDesc*	closedDescriptors = NULL;
	UserEvents	*userEvents;
	// Serializes every operation performed through this connection handle
	// (statements, connect/disconnect, end-tran). It lives in OdbcConnection
	// (not in the IscConnection attachment) so that SQLDisconnect / free can
	// exclude concurrent calls without destroying a mutex that is still held.
	classMutex::Mutex	mutex;
	bool		connected;
	bool		safeThread;
	int			connectionTimeout;	// for this connection, from TIMEOUT or loginTimeout
	int			loginTimeout;		// SQL_ATTR_LOGIN_TIMEOUT
	std::atomic<int>	requestTimeout;	// SQL_ATTR_CONNECTION_TIMEOUT, for each call of a statement
	std::atomic<int>	asyncCalls;		// of its statements, not finished
	bool		asyncEnabled;			// SQL_ATTR_ASYNC_ENABLE for new statements
	const bool	fullAsync;				// see managerSupportsAsync()
	AsyncCall	asyncCall;				// connecting, disconnecting and ending transactions
	JString		dsn;
	JString		description;
	JString		filedsn;
	JString		savedsn;
	JString		databaseName;
	JString		databaseServerName;
	int			databaseAccess;
	JString		client;
	JString		account;
	JString		password;
	JString		role;
	JString		charset;
	JString		jdbcDriver;
	JString		pageSize;
	JString		setCompatBindStr;
	JString		connSettings;		// SQL to execute after connecting
	bool		enableCompatBind;
	bool		enableWireCompression;
	bool		columnCharset;		// only matters on Windows, see WideCodec.h
	int			optTpb;
	int			defOptions;
	JString		useSchemaIdentifier;
	JString		useLockTimeoutWaitTransactions;
	bool		quotedIdentifier;
	bool		sensitiveIdentifier;
	bool		autoQuotedIdentifier;
	bool		dialect3;
	bool		autoCommit;
	int			accessMode;
	int			transactionIsolation;
	int			cursors;			// default is SQL_CUR_USE_DRIVER
	int			statementNumber;
	int			levelBrowseConnect;
	int			charsetCode;
	WideCodec	codec;		// for the character set of the connection

	PODBC_USER_EVENTS_INTERFASE userEventsInterfase;

#ifdef _WINDOWS
#if _MSC_VER > 1000

	bool		enlistConnect;

#endif // _MSC_VER > 1000
#endif

};

class SafeConnectThread
{
	OdbcConnection * connection;
	EnvironmentShare * share;
public:
	SafeConnectThread(OdbcConnection * connect)
	{
		share = NULL;
		if(connect && connect->safeThread)
		{
			connection=connect;
			connection->Lock();

			// A connection that joined the shared transaction (DTC) also takes
			// the common EnvShare lock, so no other member executes while this
			// one does and no SQLEndTran can end the shared ITransaction
			// mid-operation. Lock order: connection -> EnvShare. The global
			// EnvironmentShare outlives every connection, so unlocking it in
			// the destructor is safe even if this operation tore the connection
			// down (e.g. SQLDisconnect).
			if ( connection->connection && connection->connection->isSharedTransaction() )
			{
				share = connection->connection->getEnvironmentShare();
				if ( share )
					share->lockShare();
				else
					share = NULL;
			}
		}
		else
			connection = NULL;
	}
	~SafeConnectThread()
	{
		if(connection)
		{
			if(share)
				share->unlockShare();
			connection->UnLock();
		}
	}
};

}; // end namespace OdbcJdbcLibrary

#endif // !defined(_ODBCCONNECTION_H_)
