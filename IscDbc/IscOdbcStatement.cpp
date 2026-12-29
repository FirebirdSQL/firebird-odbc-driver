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
 *  Copyright (c) 2003 Vladimir Tsvigun
 *  All Rights Reserved.
 */

//  
// IscOdbcStatement.cpp: interface for the IscOdbcStatement class.
//
//////////////////////////////////////////////////////////////////////

#include <stdlib.h>
#include "IscDbc.h"
#include "IscOdbcStatement.h"
#include "SQLError.h"
#include "IscResultSet.h"
#include "IscConnection.h"
#include "BinaryBlob.h"
#include "Value.h"
#include "IscStatementMetaData.h"

using namespace Firebird;

namespace IscDbcLibrary {

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

IscOdbcStatement::IscOdbcStatement(IscConnection *connection) : IscStatement (connection)
{
	statementMetaDataIPD = NULL;
	statementMetaDataIRD = NULL;
}

IscOdbcStatement::~IscOdbcStatement()
{
	delete statementMetaDataIPD;
	delete statementMetaDataIRD;
}

ResultSet* IscOdbcStatement::executeQuery()
{
	if (outputSqlda.columnsCount < 1)
		throw SQLEXCEPTION (RUNTIME_ERROR, "statement is not a Select");

	IscStatement::execute();
	getMoreResults();

	return getResultSet();
}

void IscOdbcStatement::executeMetaDataQuery()
{
	if (outputSqlda.columnsCount < 1)
		throw SQLEXCEPTION (RUNTIME_ERROR, "statement is not a Select");

	IscStatement::execute();
	getMoreResults();
}

void IscOdbcStatement::drop()
{
	IscStatement::close ();
	resultsCount = 0;
	resultsSequence	= 0;
	freeStatementHandle();
	inputSqlda.clearSqlda();
	outputSqlda.clearSqlda();
	numberColumns = 0;
}

void IscOdbcStatement::prepareStatement(const char * sqlString)
{
	IscStatement::prepareStatement (sqlString);
	getInputParameters();

	std::string newSql;
	const std::vector<int> arrayParams = replacementArrayParamForStmtUpdate( newSql );

	if ( !arrayParams.empty() )
	{
		freeStatementHandle();
		IscStatement::prepareStatement ( newSql.c_str() );
		getInputParameters();

		for ( int param : arrayParams )
			inputSqlda.Var ( param )->replaceForParamArray = true;
	}
}

void IscOdbcStatement::getInputParameters()
{
	/*
	ISC_STATUS statusVector [20];

	int dialect = connection->getDatabaseDialect ();
	connection->GDS->_dsql_describe_bind (statusVector, &statementHandle, dialect, inputSqlda);

	if (statusVector [1])
		THROW_ISC_EXCEPTION (connection, statusVector);

	if (inputSqlda.checkOverflow())
	{
		connection->GDS->_dsql_describe_bind (statusVector, &statementHandle, dialect, inputSqlda);
		if (statusVector [1])
			THROW_ISC_EXCEPTION (connection, statusVector);
	}
	*/
}

int IscOdbcStatement::getNumParams()
{
	return inputSqlda.getColumnCount();
}

StatementMetaData* IscOdbcStatement::getStatementMetaDataIPD()
{
	if (statementMetaDataIPD)
		return statementMetaDataIPD;

	statementMetaDataIPD = new IscStatementMetaData (this, &inputSqlda);

	return statementMetaDataIPD;
}

StatementMetaData* IscOdbcStatement::getStatementMetaDataIRD()
{
	if (statementMetaDataIRD)
		return statementMetaDataIRD;

	statementMetaDataIRD = new IscStatementMetaData (this, &outputSqlda);

	return statementMetaDataIRD;
}

// Offsets of the '?' markers, without those inside literals, quoted names and comments.
static std::vector<size_t> findParameterMarkers( const std::string &text )
{
	std::vector<size_t> markers;

	for ( size_t n = 0; n < text.size(); ++n )
	{
		const char ch = text[n];
		size_t end = n;

		if ( ch == '?' )
			markers.push_back( n );
		else if ( ch == '\'' || ch == '"' )	// a doubled quote just opens another literal
			end = text.find( ch, n + 1 );
		else if ( !text.compare( n, 2, "--" ) )
			end = text.find( '\n', n );
		else if ( !text.compare( n, 2, "/*" ) )
		{
			end = text.find( "*/", n + 2 );
			if ( end != std::string::npos )
				++end;
		}

		if ( end == std::string::npos )
			break;
		n = end;
	}

	return markers;
}

// Firebird cannot compare whole arrays, so in
//
//	UPDATE "TESTTBL" SET "KOD"=?,"ARRAYFLD1"=?,"ARRAYFLD2"=? WHERE "KOD" = ? AND "ARRAYFLD1" = ? AND "ARRAYFLD2" = ?
//
// params 5 and 6 become "ARRAYFLD1"[1] = ? and "ARRAYFLD2"[1] = ?.
// Returns the 1-based numbers of the params that changed and the new text.
//
std::vector<int> IscOdbcStatement::replacementArrayParamForStmtUpdate( std::string &newSql )
{
	const int numberColumns = inputSqlda.columnsCount;
	std::vector<int> params;
	std::vector<size_t> markers;
	std::string text;
	size_t copied = 0;

	auto isNameChar = []( char ch )
	{
		return isalnum( (unsigned char)ch ) || ch == '_' || ch == '$' || (unsigned char)ch >= 0x80;
	};

	for ( int n = 0; n < numberColumns; ++n )
	{
		const auto &var = inputSqlda.sqlvar.at( n );

		if ( var.sqltype != SQL_ARRAY || !var.sqlname || *var.sqlname )
			continue;

		if ( markers.empty() )
		{
			text = (const char*)sql;
			markers = findParameterMarkers( text );
			if ( markers.size() != (size_t)numberColumns )
				return {};
		}

		// Go back over "name = " from the marker.
		size_t end = markers[n];
		auto skipSpaces = [&]()
		{
			while ( end > 0 && isspace( (unsigned char)text[end - 1] ) )
				--end;
		};

		skipSpaces();
		if ( !end || text[end - 1] != '=' )
			continue;
		--end;
		skipSpaces();
		if ( !end )
			continue;

		size_t start = end;
		std::string name;
		if ( text[end - 1] == '"' )
		{
			start = end > 1 ? text.rfind( '"', end - 2 ) : std::string::npos;
			if ( start == std::string::npos )
				continue;
			name = text.substr( start + 1, end - start - 2 );
		}
		else
		{
			while ( start > 0 && isNameChar( text[start - 1] ) )
				--start;
			name = text.substr( start, end - start );
		}

		if ( name.empty() || end < copied )
			continue;

		for ( int m = 0; m < n; ++m )
		{
			const auto &varIn = inputSqlda.sqlvar.at( m );
			if ( varIn.sqltype == SQL_ARRAY && varIn.sqlname && !strcasecmp( varIn.sqlname, name.c_str() ) )
			{
				newSql.append( text, copied, end - copied );
				newSql += "[1]";
				copied = end;
				params.push_back( n + 1 );
				break;
			}
		}
	}

	if ( !params.empty() )
		newSql.append( text, copied, std::string::npos );

	return params;
}

int IscOdbcStatement::objectVersion()
{
	return INTERNALSTATEMENT_VERSION;
}

}; // end namespace IscDbcLibrary
