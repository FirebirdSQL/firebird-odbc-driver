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
 *  2002-10-11	Attachment.cpp
 *				Contributed by C. G. Alvarez
 *				Added isc_info_page_size
 *              to openDatabase()
 *
 *
 */

// Attachment.cpp: implementation of the Attachment class.
//
//////////////////////////////////////////////////////////////////////

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include <map>
#include <mutex>
#include <utility>
#include <vector>
#include "IscDbc.h"
#include "Attachment.h"
#include "SQLError.h"
#include "Parameters.h"
#include "IscConnection.h"

static char databaseInfoItems [] = { 
	isc_info_db_id,
	isc_info_db_sql_dialect,
	isc_info_base_level,
	isc_info_ods_version,
	isc_info_firebird_version,
	isc_info_version, 
	isc_info_page_size,
	isc_info_user_names,
	isc_info_end 
	};

using namespace Firebird;

namespace IscDbcLibrary {

//////////////////////////////////////////////////////////////////////
// First use of a client library
//
// Firebird 3 for Windows is built with a compiler whose static variables are not safe
// for threads. The client library and the engine fill the function table of each of their
// interfaces when they create its first object. A second thread could find the table there,
// but empty, and crashed, mostly in SQLPrepare. So the driver opens the first connection
// alone, and uses these interfaces once before the program gets the connection.

#if defined(_WINDOWS) && !defined(PREPARE_FIRST_USE)
#define PREPARE_FIRST_USE	1
#endif

static std::mutex firstUseMutex;
// Open connections for which that is done: of a client library, embedded or over a network.
// Without any, the libraries can be unloaded, and the next connection starts again.
static std::map<std::pair<void*, bool>, int> preparedConnections;

static bool needsPreparation( CFbDll * GDS )
{
#if PREPARE_FIRST_USE
	return GDS->_master->getUtilInterface()->getClientVersion() >> 8 == 3;
#else
	return false;
#endif
}

static void useInterfaces( CFbDll * GDS, IAttachment * database )
{
	IMaster * master = GDS->_master;
	ThrowStatusWrapper status( GDS->_status );
	IXpbBuilder * tpb = nullptr;
	ITransaction * transaction = nullptr;
	IBlob * blob = nullptr;
	IStatement * statement = nullptr;
	IMessageMetadata * input = nullptr;
	IMessageMetadata * output = nullptr;
	IMetadataBuilder * builder = nullptr;
	IResultSet * rows = nullptr;

	// Not worth an error: the program can still use the connection
	try
	{
		tpb = master->getUtilInterface()->getXpbBuilder( &status, IXpbBuilder::TPB, NULL, 0 );
		tpb->insertTag( &status, isc_tpb_read );
		tpb->insertTag( &status, isc_tpb_nowait );
		tpb->insertTag( &status, isc_tpb_read_committed );
		tpb->insertTag( &status, isc_tpb_rec_version );
		transaction = database->startTransaction( &status, tpb->getBufferLength( &status ), tpb->getBuffer( &status ) );

		statement = database->prepare( &status, transaction, 0, "SELECT 1 FROM RDB$DATABASE", SQL_DIALECT_V6,
			IStatement::PREPARE_PREFETCH_METADATA );
		input = statement->getInputMetadata( &status );
		output = statement->getOutputMetadata( &status );
		builder = output->getBuilder( &status );
		std::vector<unsigned char> row( output->getMessageLength( &status ) + 1 );
		rows = statement->openCursor( &status, transaction, input, NULL, output, 0 );
		rows->fetchNext( &status, row.data() );
		rows->close( &status );
		rows = nullptr;
		statement->free( &status );
		statement = nullptr;

		ISC_QUAD id;
		blob = database->createBlob( &status, transaction, &id, 0, NULL );
		blob->putSegment( &status, 1, "x" );
		blob->close( &status );
		blob = nullptr;
		blob = database->openBlob( &status, transaction, &id, 0, NULL );
		blob->close( &status );
		blob = nullptr;

		transaction->commit( &status );
		transaction = nullptr;
	}
	catch( const FbException& )
	{
	}

	if ( rows ) rows->release();
	if ( builder ) builder->release();
	if ( output ) output->release();
	if ( input ) input->release();
	if ( statement ) statement->release();
	if ( blob ) blob->release();
	if ( transaction )
	{
		CheckStatusWrapper ignored( GDS->_status );
		transaction->rollback( &ignored );
		if ( ignored.getState() & IStatus::STATE_ERRORS )
			transaction->release();
	}
	if ( tpb ) tpb->dispose();
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

Attachment::Attachment()
{
	useCount = 1;
	GDS = NULL;
	databaseHandle = NULL;
	databaseAccess = OPEN_DB;
	transactionHandle = NULL;
	admin = true;
	isRoles = false;
	userType = 8;
	charsetCode = 0; // NONE
	columnCharset = false;
	useSchemaIdentifier = 0;
	useLockTimeoutWaitTransactions = 0;
	databaseProductName = "Interbase";
	majorFb = 1;
	minorFb = 0;
	versionFb = 0;
	// openDatabase() ends before it sets these when it only drops a database
	pageSize = 0;
	overNetwork = false;
	connectionTimeout = 0;
	serverBaseLevel = 0;
	databaseDialect = SQL_DIALECT_V5;
	quotedIdentifier = true;
	sensitiveIdentifier = false;
	autoQuotedIdentifier = false;
	transactionIsolation = 0;
	preparedFirstUse = false;
}

Attachment::~Attachment()
{
	if ( preparedFirstUse )
	{
		std::lock_guard<std::mutex> lock( firstUseMutex );
		const auto prepared = preparedConnections.find( { GDS->_Handle, overNetwork } );
		if ( --prepared->second == 0 )
			preparedConnections.erase( prepared );
	}

	if ( GDS && databaseHandle ) {

		ThrowStatusWrapper status( GDS->_status );
		try
		{
			databaseHandle->detach( &status );
			databaseHandle = nullptr;
		}
		catch( ... )
		{
			if( databaseHandle ) databaseHandle->release();
			databaseHandle = nullptr;
		}
	}

	if( GDS )
	{
		delete GDS;
		GDS = NULL;
	}
}

void Attachment::loadClientLiblary( Properties *properties )
{
	const char *clientDefault = NULL;
	const char *client = properties->findValue ("client", NULL);

	if ( !client || !*client )
#if defined (_WINDOWS)
		client = "gds32.dll",
		clientDefault = "fbclient.dll";
#elif defined (__APPLE__)
		// The Firebird installer puts the library where the loader does not look.
		client = "libfbclient.dylib",
		clientDefault = "/Library/Frameworks/Firebird.framework/Libraries/libfbclient.dylib";
#else
		client = "libgds.so",
		clientDefault = "libfbclient.so";
#endif

	GDS = new CFbDll();
	if ( !GDS->LoadDll (client, clientDefault) )
	{
		JString text;
		text.Format ("Unable to connect to data source: library '%s' failed to load", client);
		throw SQLEXCEPTION( -904, 335544375l, text );
	}
}

void Attachment::createDatabase(const char *dbName, Properties *properties)
{
	if( !GDS )
		loadClientLiblary( properties );

	const char *dialect = properties->findValue ("dialect", NULL);

	if ( dialect && *dialect == '1')
		databaseDialect = SQL_DIALECT_V5;
	else
		databaseDialect = SQL_DIALECT_V6;

	const char *pagesize = properties->findValue ("pagesize", NULL);
	int pageBytes = 0;

	if (pagesize && *pagesize)
	{
		// The server chooses the nearest size that it supports
		if ( strspn( pagesize, "0123456789" ) != strlen( pagesize ) || strlen( pagesize ) > 6 )
			throw SQLEXCEPTION ( RUNTIME_ERROR, "Invalid page size for the new database" );
		pageBytes = atoi( pagesize );
	}

	// The values go to the server as parameters. In the text of CREATE DATABASE, an
	// apostrophe in the path or the password ended the literal.
	ThrowStatusWrapper status( GDS->_status );
	IXpbBuilder* dpb = nullptr;
	try
	{
		dpb = GDS->_master->getUtilInterface()->getXpbBuilder( &status, IXpbBuilder::DPB, NULL, 0 );
		dpb->insertInt( &status, isc_dpb_overwrite, 0 );
		dpb->insertInt( &status, isc_dpb_sql_dialect, databaseDialect );

		const char *user = properties->findValue ("user", NULL);

		if (user && *user)
			dpb->insertString( &status, isc_dpb_user_name, user );

		const char *password = properties->findValue ("password", NULL);

		if (password && *password)
			dpb->insertString( &status, isc_dpb_password, password );

		if (pageBytes)
			dpb->insertInt( &status, isc_dpb_page_size, pageBytes );

		const char *charset = properties->findValue ("charset", NULL);
		if ( !charset )
			charset = properties->findValue ("characterset", NULL);

		if (charset && *charset)
		{
			dpb->insertString( &status, isc_dpb_set_db_charset, charset );
			dpb->insertString( &status, isc_dpb_lc_ctype, charset );
		}

		databaseHandle =
			GDS->_prov->createDatabase( &status, dbName, dpb->getBufferLength( &status ), dpb->getBuffer( &status ) );
		dpb->dispose();
	}
	catch( const FbException& error )
	{
		if( dpb ) dpb->dispose();
		const ISC_STATUS * statusVector = error.getStatus()->getErrors();
		throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
	}
}

void Attachment::openDatabase(const char *dbName, Properties *properties)
{
	// The first connections wait for each other, the later ones only while the library is
	// loaded: that calls its first functions
	std::unique_lock<std::mutex> alone( firstUseMutex, std::defer_lock );
#if PREPARE_FIRST_USE
	alone.lock();
#endif

	if( !GDS )
		loadClientLiblary( properties );

	const bool firstUse = needsPreparation( GDS );
	if ( alone.owns_lock() && ( !firstUse
			|| preparedConnections.count( { GDS->_Handle, false } ) || preparedConnections.count( { GDS->_Handle, true } ) ) )
		alone.unlock();

	const char *dialect = properties->findValue ("dialect", NULL);

	isRoles = false;
	databaseName = dbName;
	const char emptyStr[] = "";
	std::stringstream dpb_config;

	IUtil* utl = GDS->_master->getUtilInterface();
	ThrowStatusWrapper throw_status( GDS->_status );
	IXpbBuilder* dpb = nullptr;
	try
	{
		dpb = utl->getXpbBuilder(&throw_status, IXpbBuilder::DPB, NULL, 0);

		const char *user = properties->findValue ("user", NULL);

		if (user && *user)
		{
			userName = user;
			userAccess = user;
			userType = 8;
			dpb->insertString( &throw_status, isc_dpb_user_name, user );
		}
		else
		{
			dpb->insertString( &throw_status, isc_dpb_user_name, emptyStr );
		}

		const char *password = properties->findValue ("password", NULL);

		if (password && *password)
		{
			dpb->insertString( &throw_status, isc_dpb_password, password );
		}
		else
		{
			dpb->insertString( &throw_status, isc_dpb_password, emptyStr );
		}

		const char *timeout = properties->findValue ("timeout", NULL);

		if (timeout && *timeout)
		{
			connectionTimeout = atoi(timeout);
			dpb->insertInt(&throw_status, isc_dpb_connect_timeout, connectionTimeout);
		}

		const char *role = properties->findValue ("role", NULL);

		if (role && *role)
		{
			userAccess = role;

			char *ch = (char *)(const char *)userAccess;
			while ( (*ch = UPPER ( *ch )) )
				++ch;

			userType = 13;
			isRoles = true;

			dpb->insertString(&throw_status, isc_dpb_sql_role_name, role);
		}

		const char *charset = properties->findValue ("charset", NULL);
		if ( !charset )
			charset = properties->findValue ("characterset", NULL);

		// Without it, the server uses NONE and passes text on as it is stored. Programs
		// depend on that, so another default would change what they read and write. The
		// character set of each column still comes with its metadata, for wide text.
		if (charset && *charset)
		{
			dpb->insertString(&throw_status, isc_dpb_lc_ctype, charset);
			charsetCode = findCharsetsCode( charset );
		}

		const char *property = properties->findValue ("databaseAccess", NULL);

		if ( property )
			databaseAccess = (int)(*property - '0');
		else
			databaseAccess = 0;

		//Since I don't know how to implement INT128, DECFLOAT & TIMIZONE just now
		//because there are NO appropriate ODBC SQL types in ODBC spec
		//we'll tempopary use a legacy bindings here.
		const char* enable_compat_bind = properties->findValue("EnableCompatBind", "Y");
		if( *enable_compat_bind == 'Y' )
		{
			const char* bind_cmd = properties->findValue("SetCompatBind", NULL);
			dpb->insertString(&throw_status, isc_dpb_set_bind,
				(bind_cmd && *bind_cmd) ? bind_cmd : "int128 to varchar;decfloat to legacy;time zone to legacy");
		}

		//Wire Compression
		const char* enable_wire_compression = properties->findValue("EnableWireCompression", "N");
		if (*enable_wire_compression == 'Y')
		{
			dpb_config << "WireCompression=true\n";
		}

		//store accumulated dpb config
		dpb->insertString(&throw_status, isc_dpb_config, dpb_config.str().c_str());
	}
	catch( const FbException& error )
	{
		if( dpb ) dpb->dispose();
		const ISC_STATUS * statusVector = error.getStatus()->getErrors();
		throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
	}

	CheckStatusWrapper check_status( GDS->_status );

	databaseHandle =
		GDS->_prov->attachDatabase( &check_status, dbName, dpb->getBufferLength(&check_status), dpb->getBuffer(&check_status) );

	dpb->dispose();
	dpb = nullptr;

	if ( check_status.getState() & IStatus::STATE_ERRORS )
	{
		const ISC_STATUS * statusVector = check_status.getErrors();

		if ( statusVector [1] == isc_io_error )
		{
			if ( databaseAccess == CREATE_DB )
				createDatabase( dbName, properties );
			else
			{
				JString text;
				
				switch ( statusVector [7] )
				{
				case isc_io_access_err:
					text.Format ("File Database is used by another process");
					break;

				case isc_io_open_err:
					text.Format ("File Database is not found");
					break;

				default:
					text.Format ("Unavailable Database");
					break;
				}

				throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], text, GDS->getSqlState( statusVector ) );
			}
		}
		else
			throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( &check_status ), GDS->getSqlState( statusVector ) );
	}
	else if ( databaseAccess == DROP_DB )
	{
		try
		{
			databaseHandle->dropDatabase( &throw_status );
			databaseHandle = nullptr;	// it is released with that
		}
		catch( const FbException& error )
		{
			const ISC_STATUS * statusVector = error.getStatus()->getErrors();
			throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
		}
		return;
	}

	char result [2048];
	databaseDialect = SQL_DIALECT_V5;

	databaseHandle->getInfo( &check_status, sizeof (databaseInfoItems),
	                         (const unsigned char*)databaseInfoItems, sizeof (result), (unsigned char*)result );

	if( ( check_status.getState() & IStatus::STATE_ERRORS ) == 0 )
	{
		for (auto p = result; p < result + sizeof (result) && *p != isc_info_end && *p != isc_info_truncated;)
		{
			char item = *p++;
			int length = GDS->_vax_integer (p, 2);
			p += 2;
			switch (item)
			{
			case isc_info_db_id:
				{
					char * next = p + 2 + *( p + 1 );

					databaseNameFromServer.Format( "%.*s", *( p + 1 ), p + 2 );
					databaseServerName.Format( "%.*s", *next, next + 1 );
				}
				break;

			case isc_info_db_sql_dialect:
				databaseDialect = GDS->_vax_integer (p, length);
				break;
			
			case isc_info_base_level:
				serverBaseLevel = GDS->_vax_integer (p, length);
				break;

			case isc_info_user_names:
				if ( userAccess.IsEmpty() )
				{
					userName = JString ( p + 1, (int)*p );
					userAccess = userName;
					userType = 8;
				}
				break;

			case isc_info_firebird_version:
				{
					// One text of the engine. Over a network, the server and the client add theirs.
					overNetwork = length > 0 && (unsigned char)*p > 1;
					int level = 0;
					char * start = p + 2;
					char * beg = start;
					char * end = beg + p [1];
					
					while ( beg < end )
					{
						if ( *beg >= '0' && *beg <= '9' )
						{
							switch ( ++level )
							{
							case 1:
								majorFb = atoi(beg);
								while( *++beg != '.' );
								break;
							case 2:
								minorFb = atoi(beg);
								while( *++beg != '.' );
								break;
							default:
								versionFb = atoi(beg);
								while( *beg >= '0' && *beg <= '9' || *beg == ' ')
									beg++;
								if ( *beg == '.' )
									break;
								beg = end;
								break;
							}
						}
						else
							beg++;
					}
					databaseProductName = "Firebird";
				}
				break;

			case isc_info_version:
				{
					JString productName;
					int level = 0;
					int major = 0, minor = 0, version = 0;
					char * start = p + 2;
					char * beg = start;
					char * end = beg + p [1];
					char * tmp = NULL;
					
					while ( beg < end )
					{
						if ( *beg >= '0' && *beg <= '9' )
						{
							switch ( ++level )
							{
							case 1:
								tmp = beg;
								major = atoi(beg);
								while( *++beg != '.' );
								break;
							case 2:
								minor = atoi(beg);
								while( *++beg != '.' );
								break;
							default: // Firebird (##.##.##.####) and Yaffil(##.##.####)
								version = atoi(beg);
								while( *beg >= '0' && *beg <= '9' || *beg == ' ')
									beg++;
								if ( *beg == '.' )
									break;
								if ( beg < end )
								{
									productName = JString( beg, end - beg );

									char *endBeg = beg;

									while( *endBeg != ' ' )
										endBeg++;

									databaseProductName = JString( beg, endBeg - beg );
								}
								beg = end;
								break;
							}
						}
						else
							beg++;
					}
					// Build SQL_DBMS_VER from the FIREBIRD PRODUCT version
					// (majorFb/minorFb/versionFb, captured from isc_info_firebird_version)
					// rather than from the engine / ODS-compat version parsed above.
					//
					// Background: isc_info_version returns a legacy InterBase-style
					// string whose leading digits are the ENGINE implementation
					// version (currently "6.3.x" on every supported Firebird — that
					// number tracks the wire protocol / ODS compatibility level, not
					// the Firebird release), while isc_info_firebird_version (added
					// in FB 2.x) returns the actual Firebird product version string.
					// The ODBC specification defines SQL_DBMS_VER as "the version of
					// the current DBMS product" — so reporting the engine number
					// mis-identifies every Firebird server as 6.x to every ODBC
					// consumer (downstream tools, version-gated tests, etc.).
					//
					// Fall back to the engine numbers only when isc_info_firebird_version
					// was not returned (very old InterBase / pre-2.0 Firebird), which
					// we detect as the defaults set in the Attachment constructor
					// (majorFb=1, minorFb=0, versionFb=0).
					const bool haveFbVersion =
						majorFb > 1 || minorFb > 0 || versionFb > 0;
					serverVersion.Format( "%02d.%02d.%04d %.*s %s",
						haveFbVersion ? majorFb   : major,
						haveFbVersion ? minorFb   : minor,
						haveFbVersion ? versionFb : version,
						tmp ? tmp - start : 0, start, (const char*)productName );
				}
				break;

			case isc_info_page_size:
				pageSize = GDS->_vax_integer (p, length);
				break;
			}
			p += length;
		}
	}
	
	if ( dialect && *dialect == '1')
		databaseDialect = SQL_DIALECT_V5;
	else
		databaseDialect = SQL_DIALECT_V6;

	const char* property = properties->findValue ("quoted", NULL);

	if ( property && *property == 'Y')
		quotedIdentifier = true;
	else
		quotedIdentifier = false;

	property = properties->findValue ("sensitive", NULL);

	if ( property && *property == 'Y')
		sensitiveIdentifier = true;
	else
		sensitiveIdentifier = false;

	property = properties->findValue ("autoQuoted", NULL);

	if ( property && *property == 'Y')
		autoQuotedIdentifier = true;
	else
		autoQuotedIdentifier = false;

	property = properties->findValue ("ColumnCharset", NULL);
	columnCharset = property && *property == 'Y';

	property = properties->findValue ("useSchema", NULL);

	if ( property )
	{
		switch ( *property )
		{
		case '1': // remove SCHEMA from SQL query
			useSchemaIdentifier = 1;
			break;

		case '2': // use full SCHEMA
			useSchemaIdentifier = 2;
			break;

		default:
		case '0': // set null field SCHEMA
			useSchemaIdentifier = 0;
			break;
		}
	}
	else
		useSchemaIdentifier = 0;

	property = properties->findValue ("useLockTimeout", NULL);

	if (property && *property)
	{
		// The server refuses anything else. 0 is no limit, and so is a negative value.
		const long seconds = strtol( property, NULL, 10 );
		useLockTimeoutWaitTransactions = seconds < 0 ? 0 : seconds > 32767 ? 32767 : (int)seconds;
	}

	property = properties->findValue ("dsn", NULL);

	if (property && *property)
		dsn = property;

	checkAdmin();

	if ( firstUse && databaseHandle )
	{
		if ( !alone.owns_lock() )
			alone.lock();
		int & connections = preparedConnections[ { GDS->_Handle, overNetwork } ];
		if ( !connections )
			useInterfaces( GDS, databaseHandle );
		++connections;
		preparedFirstUse = true;
	}
}

void Attachment::addRef()
{
	++useCount;
}

int Attachment::release()
{
	if (--useCount == 0)
	{
		delete this;
		return 0;
	}

	return useCount;
}

int Attachment::getDatabaseDialect()
{
	return databaseDialect;
}

void Attachment::checkAdmin()
{
	QUAD adm1 = (QUAD)71752869960019.0;
	QUAD adm2 = (QUAD)107075219978611.0;
	QUAD user = (QUAD)0;
	memcpy((void *)&user,(const char *)userName,6);

	admin = user == adm1 || user == adm2;

	if ( admin )
	{
		userAccess = "";
		userType = 0;
	}
}

bool Attachment::isAdmin()
{
	return admin;
}

JString& Attachment::getUserAccess()
{
	return userAccess;
}

int Attachment::getUserType()
{
	return userType;
}

}; // end namespace IscDbcLibrary
