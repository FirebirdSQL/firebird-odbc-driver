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

// Attachment.h: interface for the Attachment class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(_ATTACHMENT_H_)
#define _ATTACHMENT_H_

#include "Mutex.h"

namespace IscDbcLibrary {

using namespace classMutex;

class Properties;

class Attachment  
{
public:
	bool isAdmin();
	void checkAdmin();
	JString& getUserAccess();
	int getUserType();
	int getDatabaseDialect();
	inline int getUseSchemaIdentifier();
	inline int getUseLockTimeoutWaitTransactions();
	inline JString getIscStatusText ( Firebird::IStatus* status ) { return GDS->getIscStatusText( status ); }
	int release();
	void addRef();
	void loadClientLiblary( Properties *properties );
	void createDatabase(const char *dbName, Properties *properties);
	void openDatabase(const char * dbName, Properties * properties);
	Attachment();
	~Attachment();

	CFbDll		*GDS;
	//isc_db_handle databaseHandle;
	//isc_tr_handle transactionHandle; // for two phase

	Firebird::IAttachment* databaseHandle;
	Firebird::ITransaction* transactionHandle; // for two phase

	JString		dsn;
	JString		databaseName;
	JString		databaseServerName;
	JString		databaseNameFromServer;
	JString		userName;
	JString		userAccess;
	int			userType;
	JString		serverVersion;
	JString		databaseProductName;
	int			majorFb;
	int			minorFb;
	int			versionFb;
	int			charsetCode;
	int			pageSize;
	bool		overNetwork;	// not the embedded engine
	int			connectionTimeout;
	int			serverBaseLevel;	
	int			databaseDialect;
	int			useSchemaIdentifier;
	int			useLockTimeoutWaitTransactions;
	bool		quotedIdentifier;
	bool		sensitiveIdentifier;
	bool		autoQuotedIdentifier;
	bool		columnCharset;	// see WideCodec.h
	int			databaseAccess;
	int			transactionIsolation;
	int			useCount;
	bool		admin;
	bool		isRoles;
	bool		preparedFirstUse;	// see Attachment.cpp
	Mutex		mutex;
};

inline
int Attachment::getUseSchemaIdentifier()
{
	return useSchemaIdentifier;
}

inline
int Attachment::getUseLockTimeoutWaitTransactions()
{
	return useLockTimeoutWaitTransactions;
}

}; // end namespace IscDbcLibrary

#endif // !defined(_ATTACHMENT_H_)
