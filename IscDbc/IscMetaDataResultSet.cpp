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
 *	2002-08-12	IscMetaDataResultSet.cpp
 *				Added changes from C. G. Alvarez to so that
 *				SQLColAttributes() called with SQL_COLUMN_TYPE_NAME returns 
 *				the name of the type instead of the number of the type
 *
 */

// IscMetaDataResultSet.cpp: implementation of the IscMetaDataResultSet class.
//
//////////////////////////////////////////////////////////////////////

#include <string>
#include <stdio.h>
#include <string.h>
#include "IscDbc.h"
#include "IscMetaDataResultSet.h"
#include "IscDatabaseMetaData.h"
#include "IscResultSet.h"
#include "IscStatement.h"
#include "SQLError.h"
#include "IscConnection.h"
#include "IscBlob.h"
#include "Value.h"

namespace IscDbcLibrary {

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

IscMetaDataResultSet::IscMetaDataResultSet(IscDatabaseMetaData *meta) : IscResultSet (NULL)
{
	metaData = meta;
}

void IscMetaDataResultSet::prepareStatement(const char * sql)
{
	close();
	statement = new IscStatement ( metaData->connection );
	statement->setReadOnlyTransaction();
	statement->prepareStatement (sql);
	statement->execute();
	initResultSet ( statement );

	IscStatement *saveStatement = statement;
	readFromSystemCatalog();
	statement = saveStatement;
}

bool IscMetaDataResultSet::next()
{
	deleteBlobs();
	reset();
	allocConversions();

	if ( !(activePosRowInSet >= 0 && activePosRowInSet < sqlda->getCountRowsStaticCursor()) )
		return false;

	if ( activePosRowInSet )
		copyNextSqldaFromBufferStaticCursor();

	++activePosRowInSet;

    Value *value = values.values;
	int count = sqlda->columnsCount;

	for ( auto n = 0; n < count; ++n, ++value )
	{
		auto * var = &sqlda->sqlvar.at(n);
		statement->setValue( value, n + 1, *sqlda );

		if ( *var->sqlind != -1 && (var->sqltype) == SQL_VARYING )
		{
			int	&length = value->data.string.length;
			char *beg = value->data.string.string;
			char *end = beg + length;
			char *save = end;

			while ( end > beg && *(--end) == ' ');

			if ( save != end )
			{
				length = end - beg + 1;
				*(end+1) = '\0';
			}
		}
	}

	return true;
}

bool IscMetaDataResultSet::isWildcarded(const char * pattern)
{
	for (const char *p = pattern; *p; ++p)
		if (*p == '%' || *p == '\\' || *p == '*')
			return true;

	return false;
}

// The text for a query, between apostrophes. It has at most 510 bytes.
std::string IscMetaDataResultSet::getLiteral(const char * text, bool upperCase)
{
	// Names have at most 63 characters of 4 bytes, so that longer ones match nothing
	const size_t MAX_LENGTH = 255;
	size_t length = strnlen( text, MAX_LENGTH + 1 );
	std::string result;

	if ( length > MAX_LENGTH )
		for ( length = MAX_LENGTH; length && ( text[length] & 0xC0 ) == 0x80; --length )
			;	// not within a character of UTF8

	for ( size_t n = 0; n < length; ++n )
	{
		if ( text[n] == '\'' )
			result += '\'';
		result += upperCase ? UPPER( text[n] ) : text[n];
	}

	return result;
}

void IscMetaDataResultSet::expandPattern(char *& stringOut, const char *prefix, const char * string, const char * pattern)
{
	const int dialect = metaData->connection->getDatabaseDialect();
	const bool upperCase = dialect == 1 || *metaData->getIdentifierQuoteString() == ' '
		|| metaData->storesUpperCaseIdentifiers();
	const std::string name = getLiteral( pattern, upperCase );
	int len;

	// At most twice 510 bytes and some more
	if ( isWildcarded( name.c_str() ) )
		len = sprintf (stringOut, "%s (%s like '%s %%' ESCAPE '\\' or %s like '%s' ESCAPE '\\')\n",
							prefix, string, name.c_str(), string, name.c_str());
	else
		len = sprintf (stringOut, "%s %s = \'%s\'\n",prefix, string, name.c_str());

	stringOut += len;
}

void IscMetaDataResultSet::addString(char *& stringOut, const char * string, int length)
{
	int len = length ? length : (int)strlen(string);
	memcpy ( stringOut, string, len);
	stringOut += len;
}

void IscMetaDataResultSet::convertBlobToString( int indSrc, int indDst )
{
	//XSQLVAR *varDst = sqlda->Var( indDst );
	auto * varDst = sqlda->Var( indDst );
	IscBlob * blob = new IscBlob( statement, varDst->sqldata, varDst->sqlsubtype );
	blob->fetchBlob();

	*varDst->sqlind = -1;

	int length = blob->length();
	//XSQLVAR *varSrc = sqlda->Var( indSrc );
	auto * varSrc = sqlda->Var( indSrc );
	char * src = varSrc->sqldata + sizeof ( short );
	int lenSrc = varSrc->sqllen;
	*varSrc->sqlind = 0;

	if ( length > lenSrc )
		length = 255;

	blob->getBytes( 0, length, src );
	delete blob;

	*(unsigned short*)varSrc->sqldata = (unsigned short)length;
}

}; // end namespace IscDbcLibrary
