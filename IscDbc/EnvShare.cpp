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
// EnvShare.cpp: EnvShare class.
//
//////////////////////////////////////////////////////////////////////

#include "stdio.h"
#include <stdlib.h>
#ifndef _WINDOWS
#include <unistd.h>
#endif
#include "IscDbc.h"
#include "SQLError.h"
#include "EnvShare.h"
#include "IscConnection.h"
#include "Attachment.h"

using namespace Firebird;

namespace IscDbcLibrary {

EnvShare environmentShare;

EnvShare::EnvShare()
{
	listTransaction = NULL;
	clear();
}

EnvShare::~EnvShare()
{
	delete listTransaction;
}

void EnvShare::clear()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	memset( connections, 0, sizeof (connections) );
	countConnection = 0;
	transactionHandle = NULL;
}

int EnvShare::getCountConnection()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	return countConnection;
}

bool EnvShare::addConnection (IscConnection * connect)
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	if ( countConnection >= MAX_COUNT_DBC_SHARE )
		return false;
	
	int n = countConnection;

	while ( n-- )
		if ( connections[n] == connect )
			return true;

	// A started distributed transaction cannot take another attachment.
	if ( transactionHandle )
		throw SQLEXCEPTION( RUNTIME_ERROR, "a shared transaction is already active" );

	connections[countConnection++] = connect;
	return true;
}

void EnvShare::removeConnection (IscConnection * connect)
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	for (int i = 0; i < countConnection; i++ )
		if ( connections[i] == connect )
		{
			// The shared transaction cannot outlive one of its members.
			try
			{
				rollback();
			}
			catch ( const SQLException& )
			{
			}

			if ( i < countConnection - 1 )
				memmove (&connections[i], &connections[i+1], sizeof(connections[0]) * (countConnection - i - 1) );
			countConnection--;
			break;
		}
}

// Forgets the finished transaction in every connection that joined it.
void EnvShare::endTransaction()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	transactionHandle = nullptr;

	for (int i = 0; i < countConnection; i++ )
	{
		if ( connections[i]->attachment )
			connections[i]->attachment->transactionHandle = nullptr;
		connections[i]->transactionInfo.transactionPending = false;
	}
}

void EnvShare::startTransaction()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	if ( transactionHandle )
		return;

	if ( countConnection )
	{
		int i;
		CFbDll *GDS = connections[0]->GDS;

		IDtc* dtc = GDS->_master->getDtc();
		ThrowStatusWrapper status( GDS->_status );
		IDtcStart* dtcBuilder = nullptr;
		try
		{
			dtcBuilder = dtc->startBuilder( &status );

			for( i = 0; i < countConnection; i++ ) {
				dtcBuilder->addAttachment( &status, connections[i]->databaseHandle );
			}

			transactionHandle = dtcBuilder->start( &status );

			for ( i = 0; i < countConnection; i++ )
			{
				connections[i]->attachment->transactionHandle = transactionHandle;
				connections[i]->transactionInfo.transactionPending = true;
			}

			dtcBuilder = nullptr;		// start() disposes the builder
		}
		catch( const FbException& error )
		{
			if( dtcBuilder ) dtcBuilder->dispose();
			const ISC_STATUS * statusVector = error.getStatus()->getErrors();
			throw SQLEXCEPTION( GDS->getSqlCode( statusVector ), statusVector [1], GDS->getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
		}
	}
}

void EnvShare::sqlEndTran(int operation)
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	// Behave like a single connection's commitAuto/rollbackAuto: if any member
	// has an open cursor the shared transaction is retained so the cursor and
	// statement stay coherent; otherwise it is ended for good.
	if ( hasActiveCursor() )
	{
		switch (operation)
		{
		case 0: // SQL_COMMIT
			commitRetaining();
			break;

		case 1: // SQL_ROLLBACK
			rollbackRetaining();
		}
	}
	else
	{
		switch (operation)
		{
		case 0: // SQL_COMMIT
			commit();
			break;

		case 1: // SQL_ROLLBACK
			rollback();
		}
	}
}

void EnvShare::lockShare()
{
	mutex.lock();
}

void EnvShare::unlockShare()
{
	mutex.unlock();
}

bool EnvShare::hasActiveCursor()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	for (int i = 0; i < countConnection; i++ )
		if ( connections[i]->hasActiveCursor() )
			return true;

	return false;
}

void EnvShare::commit()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	if ( transactionHandle && countConnection )
	{
		CFbDll *GDS = connections[0]->GDS;
		ThrowStatusWrapper status( GDS->_status );
		try
		{
			transactionHandle->commit( &status );
			endTransaction();
		}
		catch( const FbException& error )
		{
			rollback();
			const ISC_STATUS * statusVector = error.getStatus()->getErrors();
			throw SQLEXCEPTION( GDS->getSqlCode( statusVector ), statusVector [1], GDS->getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
		}
	}
}

void EnvShare::rollback()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	if ( transactionHandle && countConnection )
	{
		CFbDll *GDS = connections[0]->GDS;
		ThrowStatusWrapper status( GDS->_status );
		try
		{
			transactionHandle->rollback( &status );
			endTransaction();
		}
		catch( const FbException& error )
		{
			if( transactionHandle ) {
				transactionHandle->release();
				endTransaction();
			}
			const ISC_STATUS * statusVector = error.getStatus()->getErrors();
			throw SQLEXCEPTION( GDS->getSqlCode( statusVector ), statusVector [1], GDS->getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
		}
	}
}

void EnvShare::commitRetaining()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	if ( transactionHandle && countConnection )
	{
		CFbDll *GDS = connections[0]->GDS;
		ThrowStatusWrapper status( GDS->_status );
		try
		{
			transactionHandle->commitRetaining( &status );
		}
		catch( const FbException& error )
		{
			const ISC_STATUS * statusVector = error.getStatus()->getErrors();
			throw SQLEXCEPTION( GDS->getSqlCode( statusVector ), statusVector [1], GDS->getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
		}
	}
}

void EnvShare::rollbackRetaining()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	if ( transactionHandle && countConnection )
	{
		CFbDll *GDS = connections[0]->GDS;
		ThrowStatusWrapper status( GDS->_status );
		try
		{
			transactionHandle->rollbackRetaining( &status );
		}
		catch( const FbException& error )
		{
			const ISC_STATUS * statusVector = error.getStatus()->getErrors();
			throw SQLEXCEPTION( GDS->getSqlCode( statusVector ), statusVector [1], GDS->getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
		}
	}
}

void EnvShare::addParamTransactionToList( CNodeParamTransaction &par )
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	int node;

	if ( !listTransaction )
		listTransaction = new ListParamTransaction( 5 );

	node = listTransaction->SearchAndInsert( &par );
	if ( node < 0 ) node = ~node;
	(*listTransaction)[node] = par;
}

bool EnvShare::findParamTransactionFromList( CNodeParamTransaction &par )
{
	if ( !listTransaction )
		return false;

	int node = listTransaction->Search( &par );

	// Without USING, one that was declared with it will do, too
	for ( int n = 0; node < 0 && !par.lengthNameUnique && n < listTransaction->GetCount(); ++n )
	{
		const CNodeParamTransaction &other = (*listTransaction)[n];
		if ( !CParamTransactionComparator::compareNames( par.nameTransaction, par.lengthNameTransaction,
				other.nameTransaction, other.lengthNameTransaction ) )
			node = n;
	}

	if ( node < 0 )
		return false;

	par = (*listTransaction)[node];
	return true;
}

JString EnvShare::getDatabaseServerName()
{
	std::lock_guard<std::recursive_mutex> lock(mutex);

	if ( databaseServerName.IsEmpty() )
	{
		ULONG nSize = 256;
#ifdef _WINDOWS
		GetComputerName( databaseServerName.getBuffer( nSize ), &nSize );
#else
		gethostname( databaseServerName.getBuffer( nSize ), nSize );
#endif
	}

	return databaseServerName;
}

}; // end namespace IscDbcLibrary
