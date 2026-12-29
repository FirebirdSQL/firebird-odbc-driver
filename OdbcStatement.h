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
 *
 *	Changes
 *
 *	See OdbcStatement.cpp for details of changes
 *
 */

// OdbcStatement.h: interface for the OdbcStatement class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(_ODBCSTATEMENT_H_)
#define _ODBCSTATEMENT_H_

#include "AsyncCall.h"
#include "OdbcObject.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace OdbcJdbcLibrary {

using namespace classJString;
using namespace IscDbcLibrary;

class OdbcConnection;
class OdbcDesc;
class DescRecord;
class OdbcStatement;
class OdbcConvert;

//
//	from odbcss.h
//
#define MSSQL_CA_SS_COLUMN_HIDDEN		1211 //	Column is hidden (FOR BROWSE)
#define MSSQL_CA_SS_COLUMN_KEY			1212 //	Column is key column (FOR BROWSE)

enum enFetchType { NoneFetch, Fetch, ExtendedFetch, FetchScroll };

typedef SQLRETURN (OdbcStatement::*EXECUTE_FUNCTION)();
typedef bool (ResultSet::*FETCH_FUNCTION)();

class OdbcStatement : public OdbcObject  
{
public:
	SQLRETURN sqlMoreResults();
	inline SQLRETURN fetchData( int nCountRow );
	inline SQLRETURN returnData();
	inline SQLRETURN returnDataFromExtendedFetch( int row, SQLLEN bindOffset );
#if defined(_WIN64) || !defined(_WIN32)
	SQLRETURN sqlColAttribute( int column, int fieldId, SQLPOINTER attributePtr, int bufferLength, SQLSMALLINT *strLengthPtr, SQLLEN *numericAttributePtr );
#else
	SQLRETURN sqlColAttribute( int column, int fieldId, SQLPOINTER attributePtr, int bufferLength, SQLSMALLINT *strLengthPtr, SQLPOINTER numericAttributePtr );
#endif
	SQLRETURN sqlFetchScroll (int orientation, int offset);
	SQLRETURN refreshRows( int row, int lockType );
	SQLRETURN sqlFetchScrollCursorStatic(int orientation, int offset, int rowsetSize);
	SQLRETURN sqlSetPos (SQLUSMALLINT rowNumber, SQLUSMALLINT operation, SQLUSMALLINT lockType);
	SQLRETURN sqlBulkOperations( int operation );
	SQLRETURN sqlSetScrollOptions (SQLUSMALLINT fConcurrency, SQLLEN crowKeyset, SQLUSMALLINT crowRowset);
	SQLRETURN sqlExtendedFetch (int orientation, int offset, SQLULEN *rowCountPointer, SQLUSMALLINT *rowStatusArray);
	SQLRETURN sqlRowCount (SQLLEN *rowCount);
	SQLRETURN checkCursorCanChange();
	SQLRETURN sqlSetStmtAttr (int attribute, SQLPOINTER ptr, int length);
	SQLRETURN sqlParamData(SQLPOINTER *ptr);	// Carlos Guzmán Álvarez
	SQLRETURN abandonNeedData( DescRecord * binding, SQLRETURN ret );
	SQLRETURN putData( DescRecord *binding, SQLPOINTER value, SQLLEN valueSize );
	SQLRETURN	sqlPutData (SQLPOINTER value, SQLLEN valueSize);
	SQLRETURN sqlGetTypeInfo (int dataType);
	bool 	registerOutParameter();
	SQLRETURN inputParam( bool arrayColumnWiseBinding = false, bool newParamSet = false );
	SQLRETURN executeStatement();
	SQLRETURN executeStatementParamArray();
	SQLRETURN executeProcedure();
	void setProcedureResultSet();
	// closing a result set makes the statement forget its type, but not how to run it
	bool isProcedure(){ return execute == &OdbcStatement::executeProcedure || statement->isActiveProcedure(); }
	void setDataAtExec( bool arrayColumnWiseBinding );
	SQLPOINTER getParamAddress( DescRecord * record );
	SQLRETURN executeProcedureParamSet( SQLRETURN ret, bool arrayColumnWiseBinding = false );
	SQLRETURN executeCommit();
	SQLRETURN executeRollback();
	SQLRETURN executeNone();
	SQLRETURN executeCreateDatabase();
	SQLRETURN executeParamSet();
	SQLRETURN sqlGetCursorName (SQLCHAR *name, int bufferLength, SQLSMALLINT *nameLength);
	SQLRETURN sqlGetStmtAttr (int attribute, SQLPOINTER value, int bufferLength, SQLINTEGER *lengthPtr);
	SQLRETURN sqlCloseCursor();
	SQLRETURN sqlSetCursorName (SQLCHAR*name, int nameLength);
	SQLRETURN sqlProcedureColumns(SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * proc, int procLength, SQLCHAR*col,int colLength);
	SQLRETURN sqlProcedures(SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * proc, int procLength);
	SQLRETURN sqlCancel();

	bool isBusy() const { return asyncCall.isPending(); }
	SQLRETURN refuseBusy() { return asyncCall.busy.refuse(); }
	bool isConnectionBusy();	// with a call of its own, such as SQLEndTran
	SQLRETURN startAsyncCall( SQLUSMALLINT functionId, std::function<SQLRETURN()> work );
	SQLRETURN pollAsyncCall( SQLUSMALLINT functionId );
	SQLRETURN cancelledBeforeStart( SQLUSMALLINT functionId );
	bool canExecuteAsync( SQLUSMALLINT functionId );
	bool needsSqlParamData();
	AsyncCall	asyncCall;
	SQLRETURN sqlBindParameter (int parameter, int type, int cType, int sqlType, int precision, int scale, PTR ptr, int bufferLength, SQLLEN *length);
	SQLRETURN sqlDescribeParam (int parameter, SWORD* sqlType, SQLULEN*precision, SWORD*scale,SWORD*nullable);
	SQLRETURN formatParameter( int parameter );
	SQLRETURN sqlExecDirect (SQLCHAR * sql, int sqlLength);
	SQLRETURN sqlExecute();
	SQLRETURN sqlGetData (int column, int cType, PTR value, SQLLEN bufferLength, SQLLEN *length);
	SQLRETURN sqlDescribeCol (int col, SQLCHAR *colName, int nameSize, SWORD *nameLength,SWORD*sqlType,SQLULEN*precision,SWORD*scale,SWORD *nullable);
	SQLRETURN sqlNumResultCols (SWORD *columns);
	SQLRETURN sqlNumParams (SWORD *params);
	void setDynamicFunction();
	SQLRETURN sqlForeignKeys (SQLCHAR *pkCatalog, int pkCatLength, SQLCHAR*pkSchema, int pkSchemaLength,SQLCHAR*pkTable,int pkTableLength, SQLCHAR* fkCatalog,int fkCatalogLength, SQLCHAR*fkSchema, int fkSchemaLength,SQLCHAR*fkTable,int fkTableLength);
	SQLRETURN sqlPrimaryKeys (SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * table, int tableLength);
	SQLRETURN sqlStatistics (SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * table, int tableLength, int unique, int reservedSic);
	void releaseParameters();
	void releaseBindings();
	SQLRETURN sqlFreeStmt (int option);
	SQLRETURN sqlFetch();
	SQLRETURN sqlBindCol (int columnNumber, int targetType, SQLPOINTER targetValuePtr, SQLLEN bufferLength, SQLLEN *indPtr);
	void rebindColumn();
	void rebindParam(bool initAttrDataAtExec = false);
	bool isReturnValueBound();
	bool hasStreamedParam();
	bool isStreamedParam( int param );
	void beginOutputStream();
	void endOutputStream();
	bool hasOutputStream() { return outputStreamed; }
	SQLRETURN updateReturnValue();
	void resetBindings();
	void descriptorChanged(OdbcDesc * descriptor);
	void descriptorFreed(OdbcDesc * descriptor);
	bool isWaitingForDataOf(OdbcDesc * descriptor);
	SQLRETURN useDescriptor(OdbcDesc *& current, OdbcDesc * automatic, OdbcDesc * descriptor);
	DescRecord * getInputRecord( int input );
	void setResultSet (ResultSet *results, bool fromSystemCatalog = true);
	void releaseResultSet();
	void releaseStatement();
	SQLRETURN sqlPrepare (SQLCHAR *sql, int sqlLength);

	SQLRETURN sqlColumns (SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * table, int tableLength, SQLCHAR *column, int columnLength);
	SQLRETURN sqlTables (SQLCHAR* catalog, int catLength, SQLCHAR* schema, int schemaLength, SQLCHAR*table, int tableLength, SQLCHAR *type, int typeLength);
	SQLRETURN sqlTablePrivileges (SQLCHAR* catalog, int catLength, SQLCHAR* schema, int schemaLength, SQLCHAR*table, int tableLength);
	SQLRETURN sqlColumnPrivileges (SQLCHAR* catalog, int catLength, SQLCHAR* schema, int schemaLength, SQLCHAR*table, int tableLength, SQLCHAR * column, int columnLength);
	SQLRETURN sqlSpecialColumns(unsigned short rowId, SQLCHAR * catalog, int catLength, SQLCHAR * schema, int schemaLength, SQLCHAR * table, int tableLength, unsigned short scope, unsigned short nullable);
	SQLRETURN sqlSetParam (int parameter, int cType, int sqlType, int precision, int scale, PTR ptr, SQLLEN * length);
	void addBindColumn(int column, DescRecord * recordFrom, DescRecord * recordTo);
	void delBindColumn(int column);
	void addBindParam(int param, DescRecord * recordFrom, DescRecord * recordTo);
	void delBindParam(int param);
	virtual OdbcConnection* getConnection();
	virtual OdbcObjectType getType();
	OdbcStatement(OdbcConnection *connect, int statementNumber);
	~OdbcStatement();
	bool hasUnboundColumn( bool blob );
	bool changesOtherRow();
	bool isStaticCursor(){ return cursorType != SQL_CURSOR_FORWARD_ONLY && cursorScrollable == SQL_SCROLLABLE || isResultSetFromSystemCatalog; }
	int getCurrentFetched(){ return countFetched; }
	bool getSchemaFetchData(){ return applicationRowDescriptor->headBindType != SQL_BIND_BY_COLUMN; }
	inline StatementMetaData	*getStatementMetaDataIRD();
	inline void clearErrors();
	SQLRETURN prepareGetData(int column, DescRecord *recordARD);
	inline void setZeroColumn(int column);
	inline SQLRETURN transferDataToBlobParam ( DescRecord *record );
	void bindInputOutputParam(int param, DescRecord * recordApp);
	void bindOutputColumn(int column, DescRecord * recordApp);
	operator Statement* () { return statement->getStatement(); }

	OdbcConnection		*connection;
	OdbcDesc			*applicationRowDescriptor;
	OdbcDesc			*saveApplicationRowDescriptor;
	OdbcDesc			*applicationParamDescriptor;
	OdbcDesc			*saveApplicationParamDescriptor;
	OdbcDesc			*implementationRowDescriptor;
	OdbcDesc			*implementationParamDescriptor;
	OdbcDesc			*implementationGetDataDescriptor;
	OdbcConvert			*convert;
	ListBindColumn		*listBindIn;
	ListBindColumn		*listBindOut;
	ListBindColumn		*listBindGetData;
	ResultSet			*resultSet;
	EXECUTE_FUNCTION	execute;
	FETCH_FUNCTION		fetchNext;
	InternalStatement	*statement;
	StatementMetaData	*metaData;
	OdbcStatement		*bulkInsert;
	int					numberColumns;
	bool				registrationOutParameter;
	bool				isRegistrationOutParameter;
	// Streamed output parameters that the program has not finished reading
	struct StreamedParam
	{
		int	param;		// its number for the program
		int	column;		// which output value of the procedure it is
	};
	std::vector<StreamedParam>	streamedParams;
	int					currentStream;		// the one SQLParamData has returned, -1 is none yet
	std::atomic<bool>	outputStreamed;		// SQLCancel asks from another thread
	int					outputMarkers;		// of an escape sequence for a call, see sqlPrepare()
	std::string			returnValueCall;	// the text of {? = call ...}, else empty
	bool				isCallOfSelectable;	// {? = call ...} of a procedure with SUSPEND
    int                 parameterNeedData;
	bool				waitingForData;		// SQL_NEED_DATA was returned
	bool				eof;
	std::atomic<bool>	cancel;				// SQLCancel was called: no more rows
	int					countFetched;
	enFetchType			enFetch;
	JString				cursorName;
	JString				sqlPrepareString;
	bool				setPreCursorName;
	bool				preparedByProgram = false;	// with SQLPrepare, not by SQLExecDirect
	bool				isResultSetFromSystemCatalog;
	bool				isFetchStaticCursor;
	bool				schemaFetchData;

	SQLLEN				fetchRetData;
	SQLLEN				*sqldataOutOffsetPtr;
	SQLUINTEGER			enableAutoIPD;
	SQLINTEGER			useBookmarks;
	SQLINTEGER			cursorSensitivity;
	SQLPOINTER			fetchBookmarkPtr;
	SQLUINTEGER			noscanSQL;
	SQLLEN				bindOffsetColumnWiseBinding;
	SQLLEN				bindOffsetIndColumnWiseBinding;
	int					currency;
	int					cursorType;
	int					cursorScrollable;
	int					rowNumber;
	int					rowNumberParamArray;
	bool				needDataParamArray;	// an array waits for the data of row rowNumberParamArray
	SQLLEN				updateCountParamArray;
	SQLULEN				keysetSize;
	SQLULEN				extendedRowsetSize;	// SQL_ROWSET_SIZE, only for SQLExtendedFetch
	int					lastRowsetSize;
	int					rowsInRowset;		// how many rows the last fetch has returned
	int					rowInRowset;		// where SQLSetPos has put the cursor, from 1; 0 is nowhere
	int					forwardRow;			// the same for a forward-only cursor; 0 is the row that was fetched last
	bool				rowChosen;			// SQLSetPos has chosen a row of the block
	std::vector<char>	keptRows;			// the rowset of a forward-only cursor, if SQLGetData can need it
	bool				closeCursorAtEnd;	// the last row has blobs to read, so the next fetch closes the cursor
	SQLLEN				indicatorRowNumber;
	int					maxRows;
	int					forwardRowsFetched;	// rows read from a forward-only cursor, for maxRows
	int limitRowCount( int count ) { return maxRows > 0 && count > maxRows ? maxRows : count; }
	int					maxLength;

	// A call that can wait for the server. SQLCancel and SQL_ATTR_QUERY_TIMEOUT
	// interrupt the connection only while such a call of this statement runs, so
	// they never stop what another statement does on the same connection.
	class ServerCall
	{
	public:
		explicit ServerCall( OdbcStatement * stmt ) : statement( stmt ) { statement->beginServerCall(); }
		~ServerCall() { statement->endServerCall(); }
		ServerCall( const ServerCall& ) = delete;
		ServerCall& operator=( const ServerCall& ) = delete;
	private:
		OdbcStatement * statement;
	};

	using OdbcObject::postError;
	OdbcError* postError( const char *sqlState, const SQLException &exception );

private:
	typedef std::chrono::steady_clock Clock;

	void beginServerCall();
	void endServerCall();
	bool interruptCall( std::unique_lock<std::mutex>& lock );
	void watchQueryTimeout();
	void stopWatchdog();

	std::mutex				callMutex;		// guards the members below
	int						callDepth;		// calls can be nested, as in SQLExecDirect
	unsigned				callNumber;
	bool					callTimedOut;
	bool					callLimitOfConnection;	// SQL_ATTR_CONNECTION_TIMEOUT comes first
	SQLULEN					queryTimeout;	// seconds, 0 is no limit
	Clock::time_point		callDeadline;	// of the current call if there is a limit
	bool					callHasDeadline;
	std::thread				watchdog;		// started with the first call that has a limit
	std::condition_variable	watchdogWakeUp;
	bool					watchdogIdle;	// waits for a call, not for a deadline
	Clock::time_point		watchdogWakesAt;
	bool					watchdogStop;
};

}; // end namespace OdbcJdbcLibrary

#endif // !defined(_ODBCSTATEMENT_H_)
