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

//  
// EnvShare.h: interface for the EnvShare class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(_EnvShare_H_)
#define _EnvShare_H_

#include <string.h>
#include <mutex>
#include "Connection.h"
#include "ListParamTransaction.h"

namespace IscDbcLibrary {

class IscConnection;

class EnvShare : public EnvironmentShare
{
public:
	EnvShare();
	~EnvShare();

	void	startTransaction();
	void	endTransaction();
	void	commitRetaining();
	void	rollbackRetaining();
	int		getCountConnection ();
	void	sqlEndTran(int operation);

	bool	addConnection (IscConnection * connect);
	void	removeConnection (IscConnection * connect);

	void	clear();
	void	commit();
	void	rollback();

	// Serializes the shared transaction's lifecycle from the ODBC layer: the
	// guard that protects statement operations on a shared connection also
	// takes this lock, so no member executes while another ends the shared
	// ITransaction. Lock order: environment -> connection -> EnvShare.
	void	lockShare();
	void	unlockShare();

	// True if any member connection has an open cursor (so the shared
	// transaction must be retained, not committed/rolled back for good).
	bool	hasActiveCursor();

	void	addParamTransactionToList( CNodeParamTransaction &par );
	bool	findParamTransactionFromList( CNodeParamTransaction &par );
	JString getDatabaseServerName();

public:
	IscConnection	*connections[MAX_COUNT_DBC_SHARE];
	int				countConnection;
	Firebird::ITransaction*	transactionHandle;

	ListParamTransaction *listTransaction;
	JString			databaseServerName;

private:
	// Serializes the shared mutable state of the environment share: the
	// connections[] array, countConnection, transactionHandle and the
	// transaction parameter list. Every connection that opts into a shared
	// transaction (SQL_ATTR_HANDLE_DBC_SHARE) touches this state concurrently,
	// so add/remove/start/commit/rollback and the searches all lock it.
	// Recursive because commit()/rollback() call endTransaction() and
	// removeConnection() calls rollback().
	std::recursive_mutex	mutex;
};

}; // end namespace IscDbcLibrary

#endif // !defined(_EnvShare_H_)
