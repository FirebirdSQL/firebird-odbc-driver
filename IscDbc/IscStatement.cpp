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
 *	2003-03-24	IscStatement.cpp
 *				Contributed by Norbert Meyer
 *				use value->setString (length, data, true); if not, 
 *				the String is not nullterminated, but used as
 *				nullterminated String in ODBCStatement::setValue()
 *				(case SQL_C_CHAR: ...). You can also check the 
 *				length in ODBCStatement::setValue, but there is no
 *				function getStringLength...
 *
 *	2003-03-24	IscStatement.cpp
 *				Contributed by Carlos Guzman Alvarez
 *				Remove updatePreparedResultSet from OdbStatement 
 *				and achieve the same goal in another way.
 *
 *	2003-03-24	IscStatement.cpp
 *				Contributed by Vladimir Tcvigyn
 *				Fix for timestamp bug (line 497)
 *
 *	2003-03-24	IscStatement.cpp
 *				Contributed by Vladimir Tcvigyn
 *				Fix for timestamp bug (line 497)
 *
 *	2002-08-12	IscStatement.cpp
 *				Contributed by Roger Gammans
 *				Close the cursor when releasing a result set.
 *				
 *	2002-08-12	IscStatement.cpp
 *				Contributed by C. G. Alvarez
 *				Added more graceful detection of statements that do
 *				not return a result set.	
 *	
 *	2002-06-04	IscStatement.cpp
 *				Amended setValue() again. (RM)
 *				Hopefully this means that we finally 
 *				have got SQL_CHAR and SQL_VARYING right.
 *
 *	2002-05-20	Added suggestion from Bernhard Schulte
 *				o	IscStatement::setValue() amended to 
 *					fix problem with trailing blanks.
 *
 *				o	Update setValue() to support changes to the 
 *					OdbcStatement datetime routines.
 *				
 *				o	Update getIscTimeStamp() to support changes to the 
 *					OdbcStatement datetime routines.
 *
 *	2002-04-30	Added suggestions from LiWeimin
 *				o	IscStatement::setValue
 *					When writing a varchar decrement the sqllen by 2 
 *					before the test.
 *
 *				o	IscStatement::getIscDate
 *					Don't modify the date returned with this expression
 *						/ (24 * 60 * 60) + baseDate
 *					just return the date.
 */

// IscStatement.cpp: implementation of the IscStatement class.
//
//////////////////////////////////////////////////////////////////////

#include <stdlib.h>
#include <time.h>
#include "IscDbc.h"
#include "ListParamTransaction.h"
#include "IscStatement.h"
#include "IscResultSet.h"
#include "IscConnection.h"
#include "Attachment.h"
#include "IscBlob.h"
#include "IscArray.h"

#include "SQLError.h"
#include "Value.h"

static char requestInfo [] = { isc_info_sql_records,
							   isc_info_sql_stmt_type,
							   isc_info_end };

using namespace Firebird;

namespace IscDbcLibrary {

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

IscStatement::IscStatement(IscConnection *connect) :
	inputSqlda{connect, Sqlda::SQLDA_INPUT},
	outputSqlda{connect, Sqlda::SQLDA_OUTPUT}
{
	connection = connect;
	useCount = 1;
	numberColumns = 0;
	statementHandle = NULL;
	fbResultSet = nullptr;
	transactionLocal = false;
	transactionStatusChange = false;
	transactionStatusChangingToLocal = false;

	openCursor = false;
	typeStmt = stmtNone;
	resultsCount = 0;
	resultsSequence	= 0;
	summaryUpdateCount = 0;
}

IscStatement::~IscStatement()
{
	FOR_OBJECTS (IscResultSet*, resultSet, &resultSets)
		resultSet->close();
	END_FOR;

	try
	{
		if (statementHandle)
			freeStatementHandle();

		if (connection)
		{
			connection->deleteStatement (this);
			connection = NULL;
		}
	}
	catch (...)
	{
	}
}

void IscStatement::rollbackLocal()
{
	IscConnection::Uninterruptible protect( connection );
	InfoTransaction	&tr = transactionInfo;

	if ( tr.transactionHandle )
	{
		ThrowStatusWrapper status( connection->GDS->_status );
		try
		{
			tr.transactionHandle->rollback( &status );
			tr.transactionHandle = nullptr;
		} 
		catch( const FbException& error )
		{
			if( tr.transactionHandle ) {
				tr.transactionHandle->release();
				tr.transactionHandle = nullptr;
			}
			THROW_ISC_EXCEPTION( connection, error.getStatus() );
		}
	}
	tr.transactionPending = false;
}

void IscStatement::commitLocal()
{
	IscConnection::Uninterruptible protect( connection );
	InfoTransaction	&tr = transactionInfo;

	if ( tr.transactionHandle )
	{
		if ( !tr.nodeParamTransaction && transactionLocal )
			transactionLocal = false;

		ThrowStatusWrapper status( connection->GDS->_status );
		try
		{
			tr.transactionHandle->commit( &status );
			tr.transactionHandle = nullptr;
		} 
		catch( const FbException& error )
		{
			rollbackLocal();
			THROW_ISC_EXCEPTION( connection, error.getStatus() );
		}
	}
	tr.transactionPending = false;
}

void IscStatement::setReadOnlyTransaction()
{
	transactionLocal = true;

	transactionInfo.transactionHandle = NULL;
	transactionInfo.transactionIsolation = 0x00000002L; // SQL_TXN_READ_COMMITTED
	transactionInfo.transactionPending = false;
	transactionInfo.autoCommit = true;
	transactionInfo.transactionExtInit = TRA_ro | TRA_nw;
}

void IscStatement::setActiveLocalParamTransaction()
{
	transactionStatusChange = true;
	transactionStatusChangingToLocal = true;

	if ( connection->tmpParamTransaction )
	{
		CNodeParamTransaction &tmp = *connection->tmpParamTransaction;

		if ( !tmp.tpbBuffer.empty() )
		{
			if ( !transactionInfo.nodeParamTransaction )
				transactionInfo.nodeParamTransaction = new CNodeParamTransaction;

			*transactionInfo.nodeParamTransaction = tmp;
		}

		delete connection->tmpParamTransaction;
		connection->tmpParamTransaction = NULL;
	}
	else
	{
		transactionInfo.setParam( connection->transactionInfo );
	}
}

void IscStatement::delActiveLocalParamTransaction()
{
	transactionStatusChange = true;
	transactionStatusChangingToLocal = false;

	if ( transactionInfo.nodeParamTransaction )
	{
		delete transactionInfo.nodeParamTransaction;
		transactionInfo.nodeParamTransaction = NULL;
	}

	transactionInfo.setParam( connection->transactionInfo );
}

void IscStatement::declareLocalParamTransaction()
{
	transactionStatusChange = false;
	transactionStatusChangingToLocal = false;

	if ( connection->tmpParamTransaction )
	{
		CNodeParamTransaction &tmp = *connection->tmpParamTransaction;

		if ( !tmp.tpbBuffer.empty() )
		{
			if ( !transactionInfo.nodeParamTransaction )
				transactionInfo.nodeParamTransaction = new CNodeParamTransaction;

			*transactionInfo.nodeParamTransaction = tmp;
		}

		delete connection->tmpParamTransaction;
		connection->tmpParamTransaction = NULL;
	}
}

void IscStatement::switchTransaction( bool local )
{
	transactionStatusChange = true;

	if ( local && transactionInfo.nodeParamTransaction )
		transactionStatusChangingToLocal = true;
	else
		transactionStatusChangingToLocal = false;
}

ITransaction* IscStatement::startTransaction()
{
	if ( connection->shareConnected )
		return connection->startTransaction();

	InfoTransaction	*tr = transactionLocal ? &transactionInfo : &connection->transactionInfo;

	if ( !statementHandle && transactionStatusChange )
	{
		if ( transactionStatusChangingToLocal )
		{
			tr = &transactionInfo;
			transactionLocal = true;
		}
		else
		{
			tr = &connection->transactionInfo;
			transactionLocal = false;
		}

		transactionStatusChange = false;
	}

    if ( tr->transactionHandle )
        return tr->transactionHandle;

	if ( transactionStatusChange )
	{
		if ( transactionStatusChangingToLocal )
		{
			tr = &transactionInfo;
			transactionLocal = true;
		}
		else
		{
			tr = &connection->transactionInfo;
			transactionLocal = false;
		}

		transactionStatusChange = false;

		if ( tr->transactionHandle )
			return tr->transactionHandle;
	}

	if ( !connection->databaseHandle )
		throw SQLEXCEPTION( CONNECTION_ERROR, "There is no database, the connection dropped it" );

	IUtil* utl    = connection->GDS->_master->getUtilInterface();
	IXpbBuilder* tpb = nullptr;
	ThrowStatusWrapper status( connection->GDS->_status );
	try
	{
		char *tpbBuffer;
		int count;

		if ( !tr->nodeParamTransaction )
		{
			tpb = utl->getXpbBuilder(&status, IXpbBuilder::TPB, NULL, 0);

			tpb->insertTag( &status, (tr->transactionExtInit & TRA_ro) ? isc_tpb_read   : isc_tpb_write );
			tpb->insertTag( &status, (tr->transactionExtInit & TRA_nw) ? isc_tpb_nowait : isc_tpb_wait  );

			/* Isolation level */
			switch( tr->transactionIsolation )
			{
				case 0x00000008L:
					// SQL_TXN_SERIALIZABLE:
					tpb->insertTag( &status, isc_tpb_consistency );
					break;

				case 0x00000004L:
					// SQL_TXN_REPEATABLE_READ:
					tpb->insertTag( &status, isc_tpb_concurrency );
					break;

				case 0x00000001L:
					// SQL_TXN_READ_UNCOMMITTED:
					tpb->insertTag( &status, isc_tpb_read_committed );
					tpb->insertTag( &status, isc_tpb_no_rec_version );
					break;

				case 0x00000002L:
				default:
					// SQL_TXN_READ_COMMITTED:
					tpb->insertTag( &status, isc_tpb_read_committed );
					tpb->insertTag( &status, isc_tpb_rec_version );
					break;
			}

			if ( !(tr->transactionExtInit & TRA_nw) 
				&& connection->attachment->getUseLockTimeoutWaitTransactions() )
			{
				tpb->insertInt(&status, isc_tpb_lock_timeout, connection->attachment->getUseLockTimeoutWaitTransactions() );
			}
			
			count = tpb->getBufferLength(&status);
			tpbBuffer = (char*)tpb->getBuffer(&status);
		}
		else
		{
			tpbBuffer = tr->nodeParamTransaction->tpbBuffer.data();
			count = (int)tr->nodeParamTransaction->tpbBuffer.size();
			tr->autoCommit = tr->nodeParamTransaction->autoCommit;
		}

		tr->transactionHandle =
			connection->attachment->databaseHandle->startTransaction( &status, count, (const unsigned char*)tpbBuffer );

		if( tpb ) {
			tpb->dispose();
			tpb = nullptr;
		}
	}
	catch( const FbException& error )
	{
		if( tpb ) tpb->dispose();
		THROW_ISC_EXCEPTION ( connection, error.getStatus() );
	}

	if ( !tr->autoCommit )
		tr->transactionPending = true;

    return tr->transactionHandle;
}

IscResultSet* IscStatement::createResultSet()
{
	IscResultSet *resultSet = new IscResultSet (this);
	resultSets.append (resultSet);

	return resultSet;
}

void IscStatement::close()
{
	FOR_OBJECTS (IscResultSet*, resultSet, &resultSets)
		resultSet->close();
	END_FOR;

	if ( isActiveSelect() )
	{
		//openCursor = false;
		if ( transactionLocal )
		{
			if ( transactionInfo.autoCommit )
				commitLocal();
		}
		else if ( connection->transactionInfo.autoCommit )
			connection->commitAuto();
	}
}

void IscStatement::setMaxFieldSize(int max)
{
	NOT_YET_IMPLEMENTED;
}

void IscStatement::setMaxRows(int max)
{
	NOT_YET_IMPLEMENTED;
}

void IscStatement::setQueryTimeout(int seconds)
{
	NOT_YET_IMPLEMENTED;
}

bool IscStatement::execute(const char * sqlString)
{
	NOT_YET_IMPLEMENTED;

	return false;
}

int IscStatement::executeUpdate(const char * sqlString)
{
	NOT_YET_IMPLEMENTED;

	return 0;
}

int	IscStatement::getMaxFieldSize()
{
	NOT_YET_IMPLEMENTED;

	return 0;
}

int	IscStatement::getMaxRows()
{
	NOT_YET_IMPLEMENTED;

	return 0;
}

int	IscStatement::getQueryTimeout()
{
	NOT_YET_IMPLEMENTED;

	return 0;
}

void IscStatement::cancel()
{
	connection->cancelOperation();
}

ResultList* IscStatement::search(const char * searchString)
{
	NOT_YET_IMPLEMENTED;

	return NULL;
}

ResultSet* IscStatement::getResultSet()
{
	if (!statementHandle)
		throw SQLEXCEPTION (RUNTIME_ERROR, "no active statement");

    if ( !isActiveSelect() && outputSqlda.getColumnCount() < 1)
		throw SQLEXCEPTION (NO_RECORDS_FOR_FETCH, "current statement doesn't return results");
	
	return createResultSet();
}

ResultSet* IscStatement::executeQuery(const char * sqlString)
{
	NOT_YET_IMPLEMENTED;

	return NULL;
}

void IscStatement::setCursorName(const char * name)
{
	ThrowStatusWrapper status( connection->GDS->_status );
	try
	{
		statementHandle->setCursorName( &status, name );
	}
	catch( const FbException& error )
	{
		THROW_ISC_EXCEPTION ( connection, error.getStatus() );
	}
}

void IscStatement::setEscapeProcessing(bool enable)
{
	NOT_YET_IMPLEMENTED;
}

void IscStatement::addRef()
{
	++useCount;
}

int IscStatement::release()
{
	if (--useCount == 0)
		{
		delete this;
		return 0;
		}

	return useCount;
}

bool IscStatement::getMoreResults()
{
	if (resultsSequence >= resultsCount)
		return false;

	++resultsSequence;

	if (outputSqlda.getColumnCount() > 0)
		return true;

	return false;
}

int IscStatement::getUpdateCount()
{
	if (outputSqlda.getColumnCount() > 0)
		return -1;

	return summaryUpdateCount;
}

void IscStatement::deleteResultSet(IscResultSet * resultSet)
{
	resultSets.deleteItem (resultSet);
	if (resultSets.isEmpty())
	{
		bool isActiveCursor = this->isActiveCursor();
		typeStmt = stmtNone;

		if ( connection )
		{
			if ( isActiveCursor )
			{
				closeFbResultSet();
			}			
			
			if ( transactionLocal )
			{
				if ( transactionInfo.autoCommit )
					commitLocal();
			}
			else if ( connection->transactionInfo.autoCommit )
				connection->commitAuto();
		}
	}
}

void IscStatement::prepareStatement(const char * sqlString)
{
	clearResults();
	sql = sqlString;
	CFbDll * GDS = connection->GDS;

	// Make sure we have a transaction started.  Allocate a statement.

	ITransaction* transHandle = startTransaction();
	ThrowStatusWrapper status( connection->GDS->_status );
	try
	{
		int dialect = connection->getDatabaseDialect();

		statementHandle =
			connection->databaseHandle->prepare( &status, transHandle, 0, sqlString, dialect, IStatement::PREPARE_PREFETCH_METADATA );

		inputSqlda.allocBuffer( this, statementHandle->getInputMetadata( &status ) );
		outputSqlda.allocBuffer( this, statementHandle->getOutputMetadata( &status ) );

		//OOAPI gives a 100% way to check whether stmt is selectable or not.
		openCursor = ( statementHandle->getFlags(&status) & IStatement::FLAG_HAS_CURSOR );
	}
	catch( const FbException& error )
	{
		THROW_ISC_EXCEPTION ( connection, error.getStatus() );
	}

	typeStmt			= stmtPrepare;
	resultsCount		= 1;
	resultsSequence		= 0;
	int statementType	= getUpdateCounts();

	switch ( statementType )
	{
	case isc_info_sql_stmt_ddl:
		typeStmt = stmtDDL;
		break;
	case isc_info_sql_stmt_insert:
		typeStmt = stmtInsert | stmtModify;
		break;
	case isc_info_sql_stmt_update:
		typeStmt = stmtUpdate | stmtModify;
		break;
	case isc_info_sql_stmt_delete:
		typeStmt = stmtDelete | stmtModify;
		break;
	case isc_info_sql_stmt_exec_procedure:
		typeStmt = stmtProcedure;
		break;
	}

	numberColumns		= outputSqlda.getColumnCount();
}

bool IscStatement::execute()
{
	if ( isActiveSelect() && connection->transactionInfo.autoCommit && resultSets.isEmpty() )
		clearSelect();

	connection->checkCancelled();

	ThrowStatusWrapper status( connection->GDS->_status );
	try
	{
		// Make sure there is a transaction
		ITransaction* transHandle = startTransaction();

		inputSqlda.checkAndRebuild();
		auto* _imeta = inputSqlda.useExecBufferMeta ? inputSqlda.execMeta   : inputSqlda.meta;
		auto& _ibuf  = inputSqlda.useExecBufferMeta ? inputSqlda.execBuffer : inputSqlda.buffer;

		IscConnection::Execution execution( connection );
		if( openCursor == false )
		{
			statementHandle->execute( &status, transHandle, _imeta, _ibuf.data(), NULL, NULL);
		}
		else
		{
			fbResultSet = statementHandle->openCursor( &status, transHandle,
			                                           _imeta, _ibuf.data(),
			                                           outputSqlda.meta, 0 );
		}
	}
	catch( const FbException& error )
	{
		if ( connection->transactionInfo.autoCommit )
			connection->rollbackAuto();
		clearSelect();
		THROW_ISC_EXCEPTION ( connection, error.getStatus() );
	}

	resultsCount		= 1;
	resultsSequence		= 0;
	int statementType	= 0;

	try
	{
		statementType = getUpdateCounts();
	}
	catch ( const SQLException& )
	{
		// It is reported as failed, for example as cancelled. So nothing of it may stay.
		if ( connection->transactionInfo.autoCommit )
			connection->rollbackAuto();
		clearSelect();
		throw;
	}

	if ( isActiveSelect() )
		typeStmt = stmtNone;

	//* already set it on prepare()
	//openCursor = false;

	switch (statementType)
	{
	case isc_info_sql_stmt_ddl:
		{
			clearSelect();
			if ( transactionLocal )
			{
				if ( transactionInfo.autoCommit )
					commitLocal();
			}
			else if ( connection->transactionInfo.autoCommit )
				connection->commitAuto();
			freeStatementHandle();
		}
		break;

	case isc_info_sql_stmt_select:
		typeStmt = stmtSelect;
		//openCursor = true;
		break;

	case isc_info_sql_stmt_select_for_upd:
		typeStmt = stmtSelectForUpdate;
		//openCursor = true;
		break;

	case isc_info_sql_stmt_insert:
	case isc_info_sql_stmt_update:
	case isc_info_sql_stmt_delete:
		if ( transactionLocal )
		{
			if ( transactionInfo.autoCommit )
				commitLocal();
		}
		else if ( connection->transactionInfo.autoCommit )
			connection->commitAuto();
		break;
	}

	return outputSqlda.getColumnCount() > 0;
}

bool IscStatement::executeProcedure()
{
	connection->checkCancelled();

	ThrowStatusWrapper status( connection->GDS->_status );
	try
	{
		// Make sure there is a transaction
		ITransaction* transHandle = startTransaction();

		inputSqlda.checkAndRebuild();
		auto* _imeta = inputSqlda.useExecBufferMeta ? inputSqlda.execMeta   : inputSqlda.meta;
		auto& _ibuf  = inputSqlda.useExecBufferMeta ? inputSqlda.execBuffer : inputSqlda.buffer;

		IscConnection::Execution execution( connection );
		statementHandle->execute( &status, transHandle,
		                          _imeta, _ibuf.data(),
		                          outputSqlda.meta, outputSqlda.buffer.data() );
	}
	catch( const FbException& error )
	{
		if ( connection->transactionInfo.autoCommit )
			connection->rollbackAuto();
		THROW_ISC_EXCEPTION ( connection, error.getStatus() );
	}

	resultsCount		= 1;
	resultsSequence		= 0;

	try
	{
		getUpdateCounts();
	}
	catch ( const SQLException& )
	{
		if ( connection->transactionInfo.autoCommit )
			connection->rollbackAuto();
		throw;
	}

	return outputSqlda.getColumnCount() > 0;
}

// executeProcedure() leaves its transaction open in autocommit mode, because the
// output values can be BLOBs that belong to it. The caller ends the transaction
// with one of these when it has read the values; a result set does it on closing.
void IscStatement::commitAutoProcedure()
{
	if ( transactionLocal )
	{
		if ( transactionInfo.autoCommit )
			commitLocal();
	}
	else if ( connection->transactionInfo.autoCommit )
		connection->commitAuto();
}

void IscStatement::rollbackAutoProcedure()
{
	if ( transactionLocal )
	{
		if ( transactionInfo.autoCommit )
			rollbackLocal();
	}
	else if ( connection->transactionInfo.autoCommit )
		connection->rollbackAuto();
}

//////////////////////////////////////////////////////////////////////
// Batches: the sets of a parameter array go to the server together instead of
// with one round trip each. The values are collected here first, because the
// conversions give every text parameter the length of its current value, while
// all sets of a batch share one message format.
//////////////////////////////////////////////////////////////////////

static const size_t MAX_BATCH_BYTES = 8 * 1024 * 1024;	// the server accepts 16 MB by default
static const unsigned MAX_VARYING_LENGTH = 32765;
static const short BATCH_NULL = -1;

static unsigned getDataLength( const SqlProperties& properties )
{
	return properties.sqllen + ( properties.sqltype == SQL_VARYING ? sizeof( short ) : 0 );
}

bool IscStatement::canBatch()
{
	if ( connection->batchUnsupported || !isActiveModify() || outputSqlda.getColumnCount() || !inputSqlda.getColumnCount() )
		return false;

	for ( const auto& var : inputSqlda.sqlvar )
	{
		const short type = var.orgSqlProperties.sqltype;
		if ( type == SQL_BLOB || type == SQL_ARRAY || type == SQL_QUAD || var.replaceForParamArray )
			return false;
	}

	return true;
}

void IscStatement::clearBatch()
{
	batchColumns.clear();
	batchValues.clear();
	batchData.clear();
}

// Takes over the current input values. Returns false, and changes nothing, if they
// don't fit to the sets that are already there.
bool IscStatement::addBatchSet()
{
	const auto& vars = inputSqlda.sqlvar;
	const size_t numberSets = batchValues.size() / vars.size();
	std::vector<BatchColumn> columns = batchColumns;
	size_t messageLength = 0;

	columns.resize( vars.size() );

	for ( size_t n = 0; n < vars.size(); ++n )
	{
		const auto& var = vars[n];
		BatchColumn& column = columns[n];

		if ( *var.sqlind != BATCH_NULL )
		{
			if ( var.sqltype == SQL_BLOB || var.sqltype == SQL_ARRAY || var.sqltype == SQL_QUAD )
				return false;

			if ( !column.hasValue )
			{
				column.properties = var;
				column.hasValue = true;
			}
			else if ( !( column.properties == var ) )
			{
				SqlProperties& common = column.properties;

				if ( common.sqltype != SQL_TEXT || var.sqltype != SQL_TEXT || common.sqlsubtype != var.sqlsubtype
					|| common.sqlcharset != var.sqlcharset )
					return false;

				common.sqllen = MAX( common.sqllen, var.sqllen );
				column.varying = true;
				if ( common.sqllen > MAX_VARYING_LENGTH )
					return false;
			}
		}

		// with room for the length, the NULL flag and the alignment
		messageLength += ( column.hasValue ? column.properties.sqllen : var.orgSqlProperties.sqllen ) + 16;
	}

	if ( numberSets && ( numberSets + 1 ) * messageLength > MAX_BATCH_BYTES )
		return false;

	batchColumns.swap( columns );

	for ( const auto& var : vars )
	{
		BatchValue value { batchData.size(), 0, *var.sqlind == BATCH_NULL };
		if ( !value.isNull )
		{
			value.length = getDataLength( var );
			batchData.insert( batchData.end(), var.sqldata, var.sqldata + value.length );
		}
		batchValues.push_back( value );
	}

	return true;
}

// Executes the collected sets in their order, up to the first one that fails. Its
// error is thrown. batchCounts then has an entry for each set before it.
// The caller commits.
void IscStatement::executeBatch()
{
	struct Resources
	{
		IscConnection*			connection;
		IMetadataBuilder*		builder = nullptr;
		IMessageMetadata*		metadata = nullptr;
		IXpbBuilder*			options = nullptr;
		IBatch*					batch = nullptr;
		IBatchCompletionState*	result = nullptr;
		IStatus*				setStatus = nullptr;

		explicit Resources( IscConnection* connect ) : connection( connect ) {}

		// If a cancel stopped this, the server would keep the batch open and refuse
		// every later batch of the statement
		void releaseBatch()
		{
			if ( !batch )
				return;
			IscConnection::Uninterruptible protect( connection );
			batch->release();
			batch = nullptr;
		}

		~Resources()
		{
			if ( setStatus ) setStatus->dispose();
			if ( result ) result->dispose();
			releaseBatch();
			if ( options ) options->dispose();
			if ( metadata ) metadata->release();
			if ( builder ) builder->release();
		}
	} use( connection );

	const size_t numberColumns = batchColumns.size();
	const size_t numberSets = numberColumns ? batchValues.size() / numberColumns : 0;

	batchCounts.clear();
	if ( !numberSets )
		return;

	ThrowStatusWrapper status( connection->GDS->_status );

	try
	{
		ITransaction* transaction = startTransaction();

		// The message format for all sets
		use.builder = inputSqlda.meta->getBuilder( &status );
		for ( unsigned n = 0; n < numberColumns; ++n )
		{
			BatchColumn& column = batchColumns[n];
			SqlProperties& properties = column.properties;

			if ( !column.hasValue )
				properties = inputSqlda.sqlvar[n].orgSqlProperties;
			if ( column.varying )
				properties.sqltype = SQL_VARYING;

			const bool isText = properties.sqltype == SQL_TEXT || properties.sqltype == SQL_VARYING;
			use.builder->setType( &status, n, properties.sqltype );
			use.builder->setSubType( &status, n, isText ? 0 : properties.sqlsubtype );
			use.builder->setCharSet( &status, n, properties.sqlcharset );
			use.builder->setScale( &status, n, properties.sqlscale );
			use.builder->setLength( &status, n, properties.sqllen );
		}
		use.metadata = use.builder->getMetadata( &status );

		// Batches, and the length that they need, are new in Firebird 4
		size_t messageLength = 0;
		try
		{
			messageLength = use.metadata->getAlignedLength( &status );
		}
		catch ( const FbException& error )
		{
			if ( error.getStatus()->getErrors()[1] != isc_interface_version_too_old )
				throw;
			connection->batchUnsupported = true;
			const size_t alignment = 8;
			messageLength = ( use.metadata->getMessageLength( &status ) + alignment - 1 ) / alignment * alignment;
		}
		std::vector<char> messages( messageLength * numberSets );

		for ( unsigned n = 0; n < numberColumns; ++n )
		{
			const unsigned offset = use.metadata->getOffset( &status, n );
			const unsigned offsetNull = use.metadata->getNullOffset( &status, n );

			for ( size_t set = 0; set < numberSets; ++set )
			{
				const BatchValue& value = batchValues[set * numberColumns + n];
				char *message = &messages[set * messageLength];
				const short nullFlag = value.isNull ? BATCH_NULL : 0;

				memcpy( message + offsetNull, &nullFlag, sizeof( nullFlag ) );
				if ( value.isNull || !value.length )
					continue;

				char *to = message + offset;
				if ( batchColumns[n].varying )
				{
					const unsigned short length = (unsigned short)value.length;
					memcpy( to, &length, sizeof( length ) );
					to += sizeof( length );
				}
				memcpy( to, &batchData[value.offset], value.length );
			}
		}

		try
		{
			if ( !connection->batchUnsupported )
			{
				use.options = connection->GDS->_master->getUtilInterface()->getXpbBuilder( &status, IXpbBuilder::BATCH, NULL, 0 );
				use.options->insertInt( &status, IBatch::TAG_RECORD_COUNTS, 1 );
				use.batch = statementHandle->createBatch( &status, use.metadata,
					use.options->getBufferLength( &status ), use.options->getBuffer( &status ) );
			}
		}
		catch ( const FbException& error )
		{
			// Batches need Firebird 4 on both sides. Other reasons concern this statement only.
			const ISC_STATUS code = error.getStatus()->getErrors()[1];
			if ( code == isc_wish_list || code == isc_interface_version_too_old )
				connection->batchUnsupported = true;
		}

		if ( !use.batch )
		{
			for ( size_t set = 0; set < numberSets; ++set )
			{
				connection->checkCancelled();
				{
					IscConnection::Execution execution( connection );
					statementHandle->execute( &status, transaction, use.metadata, &messages[set * messageLength], NULL, NULL );
				}
				try
				{
					getUpdateCounts();
					batchCounts.push_back( summaryUpdateCount );
				}
				catch ( const SQLException& )
				{
					// A cancel or a timeout came after this set was done. It counts for
					// the next one. Without a next one, it came too late.
					batchCounts.push_back( IBatchCompletionState::SUCCESS_NO_INFO );
					if ( set + 1 < numberSets )
						throw;
				}
			}
		}
		else
		{
			connection->checkCancelled();
			use.batch->add( &status, (unsigned)numberSets, messages.data() );
			use.result = use.batch->execute( &status, transaction );

			const unsigned failed = use.result->findError( &status, 0 );
			const size_t finished = failed == IBatchCompletionState::NO_MORE_ERRORS ? numberSets : failed;

			for ( size_t set = 0; set < finished; ++set )
				batchCounts.push_back( use.result->getState( &status, (unsigned)set ) );

			if ( finished < numberSets )
			{
				use.setStatus = connection->GDS->_master->getStatus();
				use.result->getStatus( &status, use.setStatus, failed );
				THROW_ISC_EXCEPTION( connection, use.setStatus );
			}

			use.releaseBatch();
		}
	}
	catch ( const FbException& error )
	{
		THROW_ISC_EXCEPTION( connection, error.getStatus() );
	}

	resultsCount = 1;
	resultsSequence = 0;
	clearBatch();
}

void IscStatement::clearResults()
{
#if 0
	openCursor = false;
	typeStmt = stmtNone;
	closeFbResultSet();
	freeStatementHandle();
	inputSqlda.clearSqlda();
	outputSqlda.clearSqlda();
#endif
}

int IscStatement::objectVersion()
{
	return STATEMENT_VERSION;
}

int IscStatement::getUpdateCounts()
{
	char buffer [128];
	CFbDll * GDS = connection->GDS;

	ThrowStatusWrapper status( GDS->_status );
	try
	{
		statementHandle->getInfo( &status, 
						sizeof (requestInfo), (const unsigned char*)requestInfo,
						sizeof (buffer), (unsigned char*)buffer );
	}
	catch( const FbException& error )
	{
		THROW_ISC_EXCEPTION ( connection, error.getStatus() );
	}

	int statementType = 0;
	int insertCount = 0, updateCount = 0, deleteCount = 0;

	for (char *p = buffer; *p != isc_info_end;)
	{
		char item = *p++;
		int length = GDS->_vax_integer (p, 2);
		p += 2;
		switch (item)
		{
		case isc_info_sql_records:
			{
				for (char *q = p; *q != isc_info_end;)
				{
					char item = *q++;
					int l = GDS->_vax_integer (q, 2);
					q += 2;
					switch (item)
					{
					case isc_info_req_insert_count:
						insertCount = GDS->_vax_integer (q, l);
						break;

					case isc_info_req_delete_count:
						deleteCount = GDS->_vax_integer (q, l);
						break;

					case isc_info_req_update_count:
						updateCount = GDS->_vax_integer (q, l);
						break;
					}
					q += l;
				}
			}
			break;

		case isc_info_sql_stmt_type:
			statementType = GDS->_vax_integer (p, length);
			break;
		}
		p += length;
	}

	summaryUpdateCount = MAX (insertCount, deleteCount);
	summaryUpdateCount = MAX (summaryUpdateCount, updateCount);

	return statementType;
}

void IscStatement::setValue( Value *value, unsigned index, Sqlda& sqlData )
{
	auto * var = sqlData.Var( index );
	auto * buf = var->sqldata;
	
	if( sqlData.isNull( index ) )
		value->setNull();
	else
		switch ( var->sqltype )
			{
			case SQL_TEXT:
				{
				value->setString (var->sqllen, buf, true);
				}
				break;

			case SQL_VARYING:
				{
				int length = *((short*)buf);
				char *data = buf + 2;
				if ( length < var->sqllen )
				{
					data [length] = 0;
					value->setString (data, false);
				}
				else
					value->setString (length, data, true);

				}
				break;

			case SQL_BOOLEAN:
				value->setValue (*(TYPE_BOOLEAN*)buf, var->sqlscale);
				break;

			case SQL_SHORT:
				value->setValue (*(short*)buf, var->sqlscale);
				break;

			case SQL_LONG:
				value->setValue (*(int*)buf, var->sqlscale);
				break;

			case SQL_FLOAT:
				value->setValue (*(float*)buf);
				break;

			case SQL_D_FLOAT:
			case SQL_DOUBLE:
				value->setValue (*(double*)buf);
				break;

			case SQL_QUAD:
			case SQL_INT64:
				value->setValue (*(QUAD*)buf, var->sqlscale);
				break;

			case SQL_BLOB:
				{
				IscBlob* blob = new IscBlob (this, buf, var->sqlsubtype);
				value->setValue (blob);
				blob->release();
				}
				break;

			case SQL_TIMESTAMP:
				{
				ISC_TIMESTAMP *date = (ISC_TIMESTAMP*)buf;
				TimeStamp timestamp;
				timestamp.date = date->timestamp_date;
				timestamp.nanos = date->timestamp_time;
				value->setValue (timestamp);
				}
				break;

			case SQL_TYPE_DATE:
				{
				ISC_DATE date = *(ISC_DATE*)buf;
				int days = date;
				DateTime dateTime;
				dateTime.date = days; //NOMEY +
				value->setValue (dateTime);
				}
				break;

			case SQL_TYPE_TIME:
				{
				ISC_TIME data = *(ISC_TIME*)buf;
				SqlTime time;
				time.timeValue = data;
				value->setValue (time);
				}
				break;

			case SQL_ARRAY:
				{
				IscArray* blob = new IscArray (this, var);
				value->setValue (blob);
				blob->release();
				}
				break;
			}
}

ISC_DATE IscStatement::getIscDate(DateTime value)
{
	return value.date;
}

ISC_TIMESTAMP IscStatement::getIscTimeStamp(TimeStamp value)
{
	ISC_TIMESTAMP date;

	date.timestamp_date = value.date ;
	date.timestamp_time =  value.nanos;

	return date;
}

ISC_TIME IscStatement::getIscTime(SqlTime value)
{
	return value.timeValue * ISC_TIME_SECONDS_PRECISION;
}

void IscStatement::clearSelect()
{
	if ( isActiveSelect() )
	{
		resultsCount = 0;
		resultsSequence	= 0;
		closeFbResultSet();
		typeStmt = stmtNone;
		if ( transactionLocal )
		{
			if ( transactionInfo.autoCommit )
				commitLocal();
		}
		else if ( connection->transactionInfo.autoCommit )
			connection->commitAuto();
		freeStatementHandle();
	}
}

void IscStatement::freeStatementHandle()
{
	if ( connection && statementHandle )
	{
		IscConnection::Uninterruptible protect( connection );
		ThrowStatusWrapper status( connection->GDS->_status );
		try {
			statementHandle->free( &status );
			statementHandle = nullptr;
		}
		catch( const FbException& ) {}

		if( statementHandle ) {
			statementHandle->release();
			statementHandle = nullptr;
		}
	}
}

void IscStatement::closeFbResultSet()
{
	if( !fbResultSet ) return;

	IscConnection::Uninterruptible protect( connection );

	ThrowStatusWrapper status( connection->GDS->_status );
	try {
		fbResultSet->close( &status );
		fbResultSet = nullptr;
	} catch( const FbException& error ) {
		if( fbResultSet ) {
			fbResultSet->release();
			fbResultSet = nullptr;
		}
		THROW_ISC_EXCEPTION ( connection, error.getStatus() );
	}
}

}; // end namespace IscDbcLibrary
