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

// TransactionResourceAsync.cpp: Transaction Resource Async class.
//
//////////////////////////////////////////////////////////////////////

#ifdef _WINDOWS

#if _MSC_VER > 1000

#define _ATL_FREE_THREADED
#include <atlbase.h>
extern CComModule _Module;
#include <atlcom.h>
#include <atlwin.h>

#include "txdtc.h"
#include "xolehlp.h" 
#include "txcoord.h"
#include "transact.h"

#include "OdbcEnv.h"
#include "OdbcConnection.h"
#include "TransactionResourceAsync.h"
#include "ResourceManagerSink.h"
#include <stdexcept>

CComModule _Module;

namespace OdbcJdbcLibrary {

HINSTANCE instanceResourceManager = NULL;

IUnknown *transactionManager = NULL; // DTC
IResourceManagerFactory	*resourceManagerFactory = NULL;

typedef HRESULT (*DtcGetTransactionManager)( char *pszHost,
											 char *pszTmName,
											 REFIID rid,
											 DWORD	dwReserved1,
											 WORD	wcbReserved2,
											 void *pvReserved2,
											 void **ppvObject );

DtcGetTransactionManager fnDtcGetTransactionManager = NULL;

// Guards the pointers above.
static std::mutex transactionManagerMutex;

void clearAtlResource()
{
	IUnknown *manager;
	IResourceManagerFactory *factory;

	{
		std::lock_guard<std::mutex> guard( transactionManagerMutex );
		manager = transactionManager;
		factory = resourceManagerFactory;
		transactionManager = NULL;
		resourceManagerFactory = NULL;
	}

	if ( factory )
		factory->Release();
	if ( manager )
		manager->Release();
}

// The caller releases the result. NULL if the DTC is not available.
static IResourceManagerFactory* getResourceManagerFactory()
{
	std::lock_guard<std::mutex> guard( transactionManagerMutex );

	if ( !resourceManagerFactory )
	{
		IUnknown *manager = NULL;
		IResourceManagerFactory *factory = NULL;

		HRESULT hr = fnDtcGetTransactionManager( NULL,
												 NULL,
												 IID_IUnknown,
												 0,
												 0,
												 0,
												 (LPVOID*)&manager );
		if ( FAILED( hr ) || !manager )
			return NULL;

		hr = manager->QueryInterface( IID_IResourceManagerFactory, (LPVOID*)&factory );
		if ( FAILED( hr ) || !factory )
		{
			manager->Release();
			return NULL;
		}

		transactionManager = manager;
		resourceManagerFactory = factory;
	}

	resourceManagerFactory->AddRef();
	return resourceManagerFactory;
}

bool OdbcConnection::IsInstalledMsTdsInterface()
{
	std::lock_guard<std::mutex> guard( transactionManagerMutex );

	if ( !instanceResourceManager )
	{
		// Only System32 is searched, for the library and for those it needs.
		instanceResourceManager = LoadLibraryExA("xolehlp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
	
		if ( !instanceResourceManager )
			return false;

		fnDtcGetTransactionManager = (DtcGetTransactionManager)GetProcAddress(
															instanceResourceManager,
															"DtcGetTransactionManager" );
		if ( !fnDtcGetTransactionManager )
		{
			FreeLibrary( instanceResourceManager );
			instanceResourceManager = NULL;
			return false;
		}
	}

	return true;
}

bool OdbcConnection::enlistTransaction( SQLPOINTER transaction )
{
	if ( !transaction )		// SQL_DTC_DONE: the DTC ends the transaction by itself
		return true;

	if ( enlistment )
	{
		if ( enlistment->isEnlistedIn( (ITransaction*)transaction ) )
			return true;

		// The application may be told of the end before this connection is.
		if ( !enlistment->waitForEnd() )
			return false;
	}

	// The end of a shared transaction locks all of its connections, and that
	// cannot be mixed with requests that arrive on threads of the DTC.
	if ( !connection || connection->isSharedTransaction() )
		return false;

	releaseEnlistment();

	IResourceManagerFactory *factory = getResourceManagerFactory();
	if ( !factory )
		return false;

	CComObject<ResourceManagerSink> *sink = NULL;
	IResourceManagerSink *sinkInterface = NULL;
	IResourceManager *manager = NULL;
	GUID managerGuid;	// must be unique among all the processes of the DTC

	HRESULT hr = CComObject<ResourceManagerSink>::CreateInstance( &sink );
	if ( SUCCEEDED( hr ) )
	{
		sink->AddRef();
		hr = sink->QueryInterface( IID_IResourceManagerSink, (void **)&sinkInterface );
		if ( SUCCEEDED( hr ) )
			hr = CoCreateGuid( &managerGuid );
		if ( SUCCEEDED( hr ) )
			{
			char resourceManagerName[] = "OdbcJdbcRm";	// it takes no constant
			hr = factory->Create( &managerGuid, resourceManagerName, sinkInterface, &manager );
		}
		if ( sinkInterface )
			sinkInterface->Release();
		sink->Release();
	}
	factory->Release();

	if ( FAILED( hr ) || !manager )
		return false;

	TransactionResourceAsync *resource = new TransactionResourceAsync;
	const bool enlisted = resource->enlistIn( (ITransaction*)transaction, manager, this );
	manager->Release();

	if ( !enlisted )
	{
		resource->Release();
		return false;
	}

	enlistment = resource;	// takes over the reference
	return true;
}

void OdbcConnection::releaseEnlistment()
{
	if ( enlistment )
	{
		enlistment->detachConnection();
		enlistment->Release();
		enlistment = NULL;
	}
}

TransactionResourceAsync::TransactionResourceAsync( void )
{
	enTrState = TR_NONE;
	useCount = 1;	// for the creator
	enlist = NULL;
	resourceManager = NULL;
	odbcConnection = NULL;
	workLost = false;
	isoLevel = 0;
	memset( &unitOfWork, 0, sizeof( unitOfWork ) );
}

TransactionResourceAsync::~TransactionResourceAsync( void )
{
	if ( enlist )
		enlist->Release();

	if ( resourceManager )
		resourceManager->Release();
}

bool TransactionResourceAsync::enlistIn( ITransaction *transaction, IResourceManager *manager, OdbcConnection *connection )
{
	std::lock_guard<std::recursive_mutex> guard( mutex );

	// The first request may arrive before Enlist returns.
	odbcConnection = connection;
	odbcConnection->enlistConnect = true;
	enTrState = TR_ENLISTED;

	HRESULT hr = manager->Enlist( transaction,
								  this,
								  &unitOfWork,
								  &isoLevel,
								  &enlist );

	if ( FAILED( hr ) || !enlist )
	{
		finish( TR_INVALID_STATE );
		return false;
	}

	resourceManager = manager;
	resourceManager->AddRef();
	return true;
}

void TransactionResourceAsync::detachConnection( void )
{
	std::lock_guard<std::recursive_mutex> guard( mutex );

	// SQLDisconnect refuses to end a transaction that has work, unless the connection was lost
	if ( odbcConnection && odbcConnection->connection && odbcConnection->connection->getTransactionPending() )
		workLost = true;

	finish( enTrState );
}

bool TransactionResourceAsync::isEnlistedIn( ITransaction *transaction )
{
	XACTTRANSINFO info;
	memset( &info, 0, sizeof( info ) );
	if ( FAILED( transaction->GetTransactionInfo( &info ) ) )
		return false;

	std::lock_guard<std::recursive_mutex> guard( mutex );
	return enTrState == TR_ENLISTED && !memcmp( &info.uow, &unitOfWork, sizeof( unitOfWork ) );
}

// False if the transaction is still ending after a while.
bool TransactionResourceAsync::waitForEnd( void )
{
	std::unique_lock<std::recursive_mutex> guard( mutex );
	return ended.wait_for( guard, std::chrono::seconds( 10 ), [this] { return !odbcConnection; } );
}

// The connection may enlist again from here on, so call it before the DTC
// is told that the request is done.
void TransactionResourceAsync::finish( TRSTATE enState )
{
	enTrState = enState;
	if ( odbcConnection )
	{
		odbcConnection->enlistConnect = false;
		odbcConnection = NULL;
	}
	ended.notify_all();
}

// Without this the other databases would commit their part of a transaction that is incomplete.
void TransactionResourceAsync::checkWork( void )
{
	if ( workLost )
		throw std::runtime_error( "The connection ended before its work was committed" );
}

void TransactionResourceAsync::rollback( void )
{
	try
	{
		if ( odbcConnection )
			odbcConnection->connection->rollbackAuto();
	}
	catch (...)
	{
	}
}

STDMETHODIMP TransactionResourceAsync::PrepareRequest( BOOL fRetaining,
													   DWORD grfRM,
													   BOOL fWantMoniker,
													   BOOL fSinglePhase )
{
	std::lock_guard<std::recursive_mutex> guard( mutex );
	HRESULT	hr = S_OK;

	if ( TR_ENLISTED != enTrState )
	{
		finish( TR_INVALID_STATE );

		hr = enlist->PrepareRequestDone( E_UNEXPECTED, NULL, NULL );

		if ( hr != S_OK )
			return E_FAIL;

		return E_UNEXPECTED;
	}

	enTrState = TR_PREPARING;

	if ( fSinglePhase == TRUE )
	{
		try
		{
			checkWork();
			if ( odbcConnection )
				odbcConnection->connection->commitAuto();
		}
		catch (...)
		{
			rollback();
			finish( TR_INVALID_STATE );

			hr = enlist->PrepareRequestDone( E_FAIL, NULL, NULL );
			_ASSERTE( hr == S_OK );

			return E_FAIL;
		}

		finish( TR_COMMITTED );

		hr = enlist->PrepareRequestDone( XACT_S_SINGLEPHASE, NULL, NULL );

		if ( hr != S_OK )
			return E_FAIL;

		return S_OK;
	}

	try
	{
		checkWork();
		if ( odbcConnection )
			odbcConnection->connection->prepareTransaction();
	}
	catch (...)
	{
		rollback();
		finish( TR_ABORTED );

		hr = enlist->PrepareRequestDone( E_FAIL, NULL, NULL );
		_ASSERTE( hr == S_OK );

		return E_FAIL;
	}

	enTrState = TR_PREPARED;

	hr = enlist->PrepareRequestDone( S_OK, NULL, NULL );
	_ASSERTE( hr == S_OK );

	return S_OK;
}

STDMETHODIMP TransactionResourceAsync::CommitRequest( DWORD grfRM, XACTUOW *pNewUOW )
{
	std::lock_guard<std::recursive_mutex> guard( mutex );
	HRESULT	hr = S_OK;

	if ( TR_PREPARED != enTrState )
	{
		finish( TR_INVALID_STATE );

		hr = enlist->CommitRequestDone( E_UNEXPECTED );

		if ( hr != S_OK )
			return E_FAIL;

		return E_UNEXPECTED;
	}

	enTrState = TR_COMMITTING;

	try
	{
		checkWork();
		if ( odbcConnection )
			odbcConnection->connection->commitAuto();
	}
	catch (...)
	{
		finish( TR_INVALID_STATE );

		hr = enlist->CommitRequestDone( E_FAIL );
		_ASSERTE( hr == S_OK );

		return E_FAIL;
	}

	finish( TR_COMMITTED );

	hr = enlist->CommitRequestDone( S_OK );
	_ASSERTE( hr == S_OK );

	return S_OK;
}

STDMETHODIMP TransactionResourceAsync::AbortRequest( BOID *pboidReason,
													 BOOL fRetaining,
													 XACTUOW *pNewUOW )
{
	std::lock_guard<std::recursive_mutex> guard( mutex );
	HRESULT	hr = S_OK;

	if ( TR_ENLISTED != enTrState && TR_PREPARED != enTrState )
	{
		finish( TR_INVALID_STATE );

		hr = enlist->AbortRequestDone( E_UNEXPECTED );

		if ( hr != S_OK )
			return E_FAIL;

		return E_UNEXPECTED;
	}

	enTrState = TR_ABORTING;

	try
	{
		if ( odbcConnection )
			odbcConnection->connection->rollbackAuto();
	}
	catch (...)
	{
		finish( TR_INVALID_STATE );

		hr = enlist->AbortRequestDone( E_FAIL );
		_ASSERTE( hr == S_OK );

		return E_FAIL;
	}

	finish( TR_ABORTED );

	hr = enlist->AbortRequestDone( S_OK );
	_ASSERTE( hr == S_OK );

	return  S_OK;
}

STDMETHODIMP TransactionResourceAsync::TMDown( void )
{
	{
		std::lock_guard<std::recursive_mutex> guard( mutex );
		finish( TR_TMDOWN );
	}
	clearAtlResource();
	return S_OK;
}

STDMETHODIMP TransactionResourceAsync::QueryInterface( REFIID iid, LPVOID *ppv )
{
	*ppv = 0;

	if ( IID_IUnknown == iid || IID_ITransactionResourceAsync == iid )
		*ppv = this;
	else
		return ResultFromScode( E_NOINTERFACE );

	((LPUNKNOWN)*ppv)->AddRef();

	return S_OK;
}

STDMETHODIMP_ (ULONG)TransactionResourceAsync::AddRef( void )
{
	return InterlockedIncrement( &useCount );
}

STDMETHODIMP_ (ULONG)TransactionResourceAsync::Release( void )
{
	const LONG count = InterlockedDecrement( &useCount );
	if ( !count )
		delete this;
	return count;
}

}; // end namespace OdbcJdbcLibrary

#endif // _MSC_VER > 1000

#endif // _WINDOWS
