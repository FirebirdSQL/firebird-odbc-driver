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
 *  Copyright (c) 2005 Vladimir Tsvigun
 *  All Rights Reserved.
 */

// ServiceManager.cpp: implementation of the ServiceManager class.
//
//////////////////////////////////////////////////////////////////////

#include <memory.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <algorithm>
#include <string>
#include <vector>
#include "IscDbc.h"
#include "IscConnection.h"
#include "SQLError.h"
#include "Parameters.h"
#include "../SetupAttributes.h"
#include "ServiceManager.h"

using namespace Firebird;

namespace IscDbcLibrary {

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

static const char* textOrEmpty( const char *text )
{
	return text ? text : "";
}

// Length of the server in "server:path", "server/port:path" or
// "inet://server:port/path", with its last separator. 0 for a local database.
static size_t serverLength( const char *database )
{
	if ( !database || *database == '/' || *database == '\\' )
		return 0;

	const char *colon = strchr( database, ':' );
	if ( !colon )
		return 0;

	if ( !strncmp( colon, "://", 3 ) )
	{
		const char *slash = strchr( colon + 3, '/' );
		return slash ? slash - database + 1 : 0;
	}

	return colon - database > 1 ? colon - database + 1 : 0;	// "C:" is a drive
}

// The service runs on the server, so it takes the database without its name.
static const char* databaseForService( const char *database )
{
	return textOrEmpty( database ) + serverLength( database );
}

// Appends to buffer; offset never goes past the terminating null.
static void appendText( char *buffer, int capacity, int &offset, const char *format, ... )
{
	if ( offset >= capacity - 1 )
		return;

	va_list args;
	va_start( args, format );
	int length = vsnprintf( buffer + offset, capacity - offset, format, args );
	va_end( args );

	if ( length > 0 )
		offset = (std::min)( offset + length, capacity - 1 );
}

extern "C" ServiceManager* createServices()
{
	return new CServiceManager;
}

CServiceManager::CServiceManager()
{
	useCount = 1;
	GDS = NULL;
	properties = NULL;
	svcHandle = NULL;
}

CServiceManager::~CServiceManager()
{
	if( GDS && svcHandle ) {
		ThrowStatusWrapper status( GDS->_status );
		try {
			svcHandle->detach( &status );
		} catch( ... ) {
			svcHandle->release();
		}
		svcHandle = nullptr;
	}
	if( GDS )
		delete GDS;
}

Properties* CServiceManager::allocProperties()
{
	return new Parameters;
}

void CServiceManager::attachServiceManager()
{
	std::string svcName = "service_mgr";
	const char *param;

	IUtil* utl = GDS->_master->getUtilInterface();
	ThrowStatusWrapper status( GDS->_status );
	IXpbBuilder* spb = nullptr;
	try
	{
		spb = utl->getXpbBuilder(&status, IXpbBuilder::SPB_ATTACH, NULL, 0);

		param = properties->findValue( SETUP_USER, NULL );
		if ( param )
			spb->insertString(&status, isc_spb_user_name, param);

		param = properties->findValue( SETUP_PASSWORD, NULL );
		if ( param )
			spb->insertString(&status, isc_spb_password, param);

		// The server of the database, or the one of the window when it has no database
		param = properties->findValue( SETUP_DBNAME, NULL );
		if ( size_t length = serverLength( param ) )
			svcName.insert( 0, param, length );
		else if ( !param || !*param )
		{
			param = properties->findValue( "serverName", NULL );
			if ( param && *param )
				svcName = std::string( param ) + ":service_mgr";
		}

		svcHandle = GDS->_prov->attachServiceManager( &status, svcName.c_str(), spb->getBufferLength(&status), spb->getBuffer(&status) );
		spb->dispose();
		spb = nullptr;
	}
	catch( const FbException& error )
	{
		if( spb ) spb->dispose();
		const ISC_STATUS * statusVector = error.getStatus()->getErrors();
		throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
	}
}

void CServiceManager::startBackupDatabase( Properties *prop, ULONG options )
{
	const char *param;
	ULONG tempVal;
	properties = prop;	

	if ( !GDS )
		loadShareLibrary();

	attachServiceManager();

	IUtil* utl = GDS->_master->getUtilInterface();
	ThrowStatusWrapper status( GDS->_status );
	IXpbBuilder* spb = nullptr;
	try
	{
		spb = utl->getXpbBuilder(&status, IXpbBuilder::SPB_START, NULL, 0);

		spb->insertTag( &status, isc_action_svc_backup );

		param = properties->findValue( SETUP_DBNAME, NULL );
		spb->insertString( &status, isc_spb_dbname, databaseForService( param ) );

		param = properties->findValue( "backupFile", NULL );
		spb->insertString( &status, isc_spb_bkp_file, textOrEmpty( param ) );

		if ( options )
		{
			spb->insertInt( &status, isc_spb_options, options );
		}

		spb->insertTag( &status, isc_spb_verbose );

		param = properties->findValue( "blockingFactor", "0" );
		tempVal = atol( param );
		if ( tempVal )
		{
			spb->insertInt( &status, isc_spb_bkp_factor, tempVal );
		}

		svcHandle->start( &status, spb->getBufferLength(&status), spb->getBuffer(&status) );
		spb->dispose();
		spb = nullptr;
	}
	catch( const FbException& error )
	{
		if( spb ) spb->dispose();
		const ISC_STATUS * statusVector = error.getStatus()->getErrors();
		throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
	}
}

void CServiceManager::startRestoreDatabase( Properties *prop, ULONG options )
{
	const char *param;
	ULONG sizeVal;

	properties = prop;

	if ( !GDS )
		loadShareLibrary();

	attachServiceManager();

	IUtil* utl = GDS->_master->getUtilInterface();
	ThrowStatusWrapper status( GDS->_status );
	IXpbBuilder* spb = nullptr;
	try
	{
		spb = utl->getXpbBuilder(&status, IXpbBuilder::SPB_START, NULL, 0);

		spb->insertTag( &status, isc_action_svc_restore );

		if ( !(options & isc_spb_res_replace) )
			options |= isc_spb_res_create;

		if ( options )
		{
			spb->insertInt( &status, isc_spb_options, options );
		}

		spb->insertTag( &status, isc_spb_verbose );

		param = properties->findValue( SETUP_PAGE_SIZE, "0" );
		sizeVal = atol( param );
		if ( sizeVal )
		{
			spb->insertInt( &status, isc_spb_res_page_size, sizeVal );
		}

		param = properties->findValue( "buffersSize", "0" );
		sizeVal = atol( param );
		if ( sizeVal )
		{
			spb->insertInt( &status, isc_spb_res_buffers, sizeVal );
		}

		param = properties->findValue( "backupFile", NULL );
		spb->insertString( &status, isc_spb_bkp_file, textOrEmpty( param ) );

		param = properties->findValue( SETUP_DBNAME, NULL );
		spb->insertString( &status, isc_spb_dbname, databaseForService( param ) );
		
		svcHandle->start( &status, spb->getBufferLength(&status), spb->getBuffer(&status) );
		spb->dispose();
		spb = nullptr;
	}
	catch( const FbException& error )
	{
		if( spb ) spb->dispose();
		const ISC_STATUS * statusVector = error.getStatus()->getErrors();
		throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
	}
}

void CServiceManager::exitRestoreDatabase()
{
	IAttachment* databaseHandle = NULL;
	const char *param;

	if ( !GDS )
		loadShareLibrary();

	param = properties->findValue( "noReadOnly", NULL );
	if ( param && *param == 'N')
 	{
		IUtil* utl = GDS->_master->getUtilInterface();
		IXpbBuilder* dpb = nullptr;
		ThrowStatusWrapper status( GDS->_status );

		try
		{
			dpb = utl->getXpbBuilder( &status, IXpbBuilder::DPB, NULL, 0 );

			param = properties->findValue( SETUP_USER, NULL );
			if ( param )
				dpb->insertString( &status, isc_dpb_user_name, param );

			param = properties->findValue( SETUP_PASSWORD, NULL );
			if ( param )
				dpb->insertString( &status, isc_dpb_password, param );

			char ch = 1;
			dpb->insertBytes( &status, isc_dpb_set_db_readonly, &ch, 1 );

			param = properties->findValue( SETUP_DBNAME, NULL );
						
			databaseHandle = GDS->_prov->attachDatabase( &status, textOrEmpty( param ), dpb->getBufferLength(&status), dpb->getBuffer(&status) );
			databaseHandle->detach( &status );
			dpb->dispose();
			dpb = nullptr;
		}
		catch( const FbException& error )
		{
			if( dpb ) dpb->dispose();

			if( databaseHandle ) try {
				databaseHandle->detach( &status );
			} catch( ... ) {
				databaseHandle->release();
			}

			const ISC_STATUS * statusVector = error.getStatus()->getErrors();
			throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
		}
	}
}

void CServiceManager::startStaticticsDatabase( Properties *prop, ULONG options )
{
	const char *param;
	properties = prop;

	if ( !GDS )
		loadShareLibrary();

	attachServiceManager();

	IUtil* utl = GDS->_master->getUtilInterface();
	ThrowStatusWrapper status( GDS->_status );
	IXpbBuilder* spb = nullptr;
	try
	{
		spb = utl->getXpbBuilder(&status, IXpbBuilder::SPB_START, NULL, 0);

		spb->insertTag( &status, isc_action_svc_db_stats );

		param = properties->findValue( SETUP_DBNAME, NULL );
		spb->insertString( &status, isc_spb_dbname, databaseForService( param ) );

		if ( options )
		{
			spb->insertInt( &status, isc_spb_options, options );
		}

		svcHandle->start( &status, spb->getBufferLength(&status), spb->getBuffer(&status) );
		spb->dispose();
		spb = nullptr;
	}
	catch( const FbException& error )
	{
		if( spb ) spb->dispose();
		const ISC_STATUS * statusVector = error.getStatus()->getErrors();
		throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
	}
}

void CServiceManager::startShowDatabaseLog( Properties *prop )
{
	properties = prop;

	if ( !GDS )
		loadShareLibrary();
	
	attachServiceManager();

	IUtil* utl = GDS->_master->getUtilInterface();
	ThrowStatusWrapper status( GDS->_status );
	IXpbBuilder* spb = nullptr;
	try
	{
		spb = utl->getXpbBuilder(&status, IXpbBuilder::SPB_START, NULL, 0);
		spb->insertTag( &status, isc_action_svc_get_ib_log );		
		
		svcHandle->start( &status, spb->getBufferLength(&status), spb->getBuffer(&status) );
		spb->dispose();
		spb = nullptr;
	}
	catch( const FbException& error )
	{
		if( spb ) spb->dispose();
		const ISC_STATUS * statusVector = error.getStatus()->getErrors();
		throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
	}
}

void CServiceManager::startRepairDatabase( Properties *prop, ULONG options, ULONG optionsValidate )
{
	const char *param;
	properties = prop;

	if ( !GDS )
		loadShareLibrary();

	attachServiceManager();

	IUtil* utl = GDS->_master->getUtilInterface();
	ThrowStatusWrapper status( GDS->_status );
	IXpbBuilder* spb = nullptr;
	try
	{
		spb = utl->getXpbBuilder(&status, IXpbBuilder::SPB_START, NULL, 0);
		
		spb->insertTag( &status, isc_action_svc_repair );

		param = properties->findValue( SETUP_DBNAME, NULL );
		spb->insertString( &status, isc_spb_dbname, databaseForService( param ) );

		if ( options )
		{
			spb->insertInt( &status, isc_spb_options, options );
		}

		if ( optionsValidate )
		{
			spb->insertInt( &status, isc_spb_options, optionsValidate );
		}
	
		svcHandle->start( &status, spb->getBufferLength(&status), spb->getBuffer(&status) );
		spb->dispose();
		spb = nullptr;
	}
	catch( const FbException& error )
	{
		if( spb ) spb->dispose();
		const ISC_STATUS * statusVector = error.getStatus()->getErrors();
		throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
	}
}

void CServiceManager::startUsersQuery( Properties *prop )
{
	const char *param;
	const char *paramUser;
	ULONG tempVal;
	properties = prop;

	if ( !GDS )
		loadShareLibrary();

	attachServiceManager();

	IUtil* utl = GDS->_master->getUtilInterface();
	ThrowStatusWrapper status( GDS->_status );
	IXpbBuilder* spb = nullptr;
	try
	{
		spb = utl->getXpbBuilder(&status, IXpbBuilder::SPB_START, NULL, 0);

		do
		{
			paramUser = properties->findValue( "userName", NULL );

			param = properties->findValue( "displayUser", NULL );
			if ( param && *param )
			{
				spb->insertTag( &status, isc_action_svc_display_user );
				if ( paramUser && *paramUser )
				{
					spb->insertString( &status, isc_spb_sec_username, paramUser );
				}
				break;
			}

			param = properties->findValue( "deleteUser", NULL );
			if ( param && *param )
			{
				spb->insertTag( &status, isc_action_svc_delete_user );
				if ( paramUser && *paramUser )
				{
					spb->insertString( &status, isc_spb_sec_username, paramUser );
				}
				break;
			}

			param = properties->findValue( "addUser", NULL );
			if ( param && *param )
			{
				spb->insertTag( &status, isc_action_svc_add_user );
			}
			else
			{
				param = properties->findValue( "modifyUser", NULL );
				if ( param && *param )
				{
					spb->insertTag( &status, isc_action_svc_modify_user );
				}
			}

			if ( paramUser && *paramUser )
			{
				spb->insertString( &status, isc_spb_sec_username, paramUser );
			}

			param = properties->findValue( "userPassword", NULL );
			if ( param && *param )
			{
				spb->insertString( &status, isc_spb_sec_password, param );
			}

			param = properties->findValue( "firstName", NULL );
			if ( param && *param )
			{
				spb->insertString( &status, isc_spb_sec_firstname, param );
			}
			param = properties->findValue( "middleName", NULL );
			if ( param && *param )
			{
				spb->insertString( &status, isc_spb_sec_middlename, param );
			}
			param = properties->findValue( "lastName", NULL );
			if ( param && *param )
			{
				spb->insertString( &status, isc_spb_sec_lastname, param );
			}

			param = properties->findValue( "groupId", NULL );
			if ( param && *param )
			{
				tempVal = atol( param );
				spb->insertInt( &status, isc_spb_sec_groupid, tempVal );
			}
			param = properties->findValue( "userId", NULL );
			if ( param && *param )
			{
				tempVal = atol( param );
				spb->insertInt( &status, isc_spb_sec_userid, tempVal );
			}

		} while ( false );

		svcHandle->start( &status, spb->getBufferLength(&status), spb->getBuffer(&status) );
		spb->dispose();
		spb = nullptr;
	}
	catch( const FbException& error )
	{
		if( spb ) spb->dispose();
		const ISC_STATUS * statusVector = error.getStatus()->getErrors();
		throw SQLEXCEPTION ( GDS->getSqlCode( statusVector ), statusVector [1], getIscStatusText( error.getStatus() ), GDS->getSqlState( statusVector ) );
	}
}

// Reads the length of a response item, limited to the bytes that were received.
int CServiceManager::readLength( char *&p, const char *end )
{
	if ( end - p < (int)sizeof ( ISC_USHORT ) )
	{
		p = (char*)end;
		return 0;
	}

	int length = (ISC_USHORT)GDS->_vax_integer( p, sizeof ( ISC_USHORT ) );
	p += sizeof ( ISC_USHORT );
	return (std::min)( length, (int)( end - p ) );
}

// Copies the text item of a response to outBuffer and counts the format errors.
bool CServiceManager::readTextResponse( char *respBuffer, char item, char *outBuffer, int lengthOut,
										int &lengthRealOut, int &countError )
{
	const char *end = respBuffer + RESPONSE_BUFFER;
	char *p = respBuffer;
	bool nextQuery = *p++ == item;
	int offset = 0;

	*outBuffer = '\0';
	int len = readLength( p, end );

	if ( len )
	{
		appendText( outBuffer, lengthOut, offset, "%.*s", len, p );
		p += len;

		if ( p < end && *p != isc_info_truncated && *p != isc_info_end )
		{
			appendText( outBuffer, lengthOut, offset, "\nFormat error ... encountered <%d>", *p );
			++countError;
		}
	}
	else if ( p < end && *p == isc_info_data_not_ready )
		appendText( outBuffer, lengthOut, offset, "\n%s", "no data available at this moment" );
	else
	{
		if ( p < end && *p != isc_info_end )
		{
			appendText( outBuffer, lengthOut, offset, "\nFormat error ... <%d>", *p );
			++countError;
		}
		nextQuery = false;
	}

	lengthRealOut = offset;
	return nextQuery;
}

bool CServiceManager::nextQuery( char *outBuffer, int lengthOut, int &lengthRealOut, int &countError )
{
	char sendBuffer[] = { isc_info_svc_line };
	char respBuffer[RESPONSE_BUFFER] = { 0 };
	CheckStatusWrapper status( GDS->_status );

	svcHandle->query( &status, 0, NULL,
					  sizeof( sendBuffer ), (const unsigned char*)sendBuffer,
					  RESPONSE_BUFFER, (unsigned char*)respBuffer );

	if ( status.getState() & IStatus::STATE_ERRORS )
	{
		const ISC_STATUS * statusVector = status.getErrors();
		if ( *respBuffer != isc_info_svc_line )
			throw SQLEXCEPTION( GDS->getSqlCode( statusVector ), statusVector[1], getIscStatusText( &status ), GDS->getSqlState( statusVector ) );
		++countError;
	}

	return readTextResponse( respBuffer, isc_info_svc_line, outBuffer, lengthOut, lengthRealOut, countError );
}

bool CServiceManager::nextQueryLimboTransactionInfo( char *outBuffer, int lengthOut, int &lengthRealOut )
{
	char sendBuffer[] = { isc_info_svc_limbo_trans };
	char respBuffer[RESPONSE_BUFFER] = { 0 };
	int countError = 0;
	CheckStatusWrapper status( GDS->_status );

	svcHandle->query( &status, 0, NULL,
					  sizeof( sendBuffer ), (const unsigned char*)sendBuffer,
					  RESPONSE_BUFFER, (unsigned char*)respBuffer );

	if ( status.getState() & IStatus::STATE_ERRORS )
	{
		const ISC_STATUS * statusVector = status.getErrors();
		throw SQLEXCEPTION( GDS->getSqlCode( statusVector ), statusVector[1], getIscStatusText( &status ), GDS->getSqlState( statusVector ) );
	}

	return readTextResponse( respBuffer, isc_info_svc_limbo_trans, outBuffer, lengthOut, lengthRealOut, countError );
}

// Fills outBuffer with a list of UserInfo, each followed by its texts.
// Returns false when there is no user; users that do not fit are left out.
bool CServiceManager::nextQueryUserInfo( char *outBuffer, int lengthOut, int &lengthRealOut )
{
	char sendBuffer[] = { isc_info_svc_get_users };
	std::vector<char> respBuffer( USERS_RESPONSE_BUFFER );
	CheckStatusWrapper status( GDS->_status );

	lengthRealOut = 0;
	svcHandle->query( &status, 0, NULL,
					  sizeof( sendBuffer ), (const unsigned char*)sendBuffer,
					  (unsigned)respBuffer.size(), (unsigned char*)respBuffer.data() );

	if ( status.getState() & IStatus::STATE_ERRORS )
	{
		const ISC_STATUS * statusVector = status.getErrors();
		throw SQLEXCEPTION( GDS->getSqlCode( statusVector ), statusVector[1], getIscStatusText( &status ), GDS->getSqlState( statusVector ) );
	}

	char *p = respBuffer.data();
	if ( *p++ != isc_info_svc_get_users )
		return false;

	const int length = readLength( p, respBuffer.data() + respBuffer.size() );
	const char *end = p + length;
	char *out = outBuffer;
	const char *outEnd = outBuffer + lengthOut;
	UserInfo *info = NULL;
	bool valid = true;

	auto copyText = [&]() -> char*
	{
		int len = readLength( p, end );
		if ( outEnd - out <= len )
		{
			valid = false;
			return NULL;
		}
		char *text = out;
		memcpy( text, p, len );
		text[len] = '\0';
		p += len;
		out += len + 1;
		return text;
	};

	auto readNumber = [&]() -> int
	{
		if ( end - p < (int)sizeof ( ISC_ULONG ) )
		{
			valid = false;
			return 0;
		}
		int value = GDS->_vax_integer( p, sizeof ( ISC_ULONG ) );
		p += sizeof ( ISC_ULONG );
		return value;
	};

	while ( valid && p < end )
	{
		const char item = *p++;

		if ( item == isc_spb_sec_username )
		{
			const size_t used = out - outBuffer;
			const size_t start = ( used + alignof( UserInfo ) - 1 ) / alignof( UserInfo ) * alignof( UserInfo );
			if ( start + sizeof ( UserInfo ) > (size_t)lengthOut )
				break;

			UserInfo *next = (UserInfo*)( outBuffer + start );
			memset( next, 0, sizeof ( UserInfo ) );
			out = (char*)( next + 1 );

			next->userName = copyText();
			if ( !next->userName )
				break;

			if ( info )
				info->next = next;
			info = next;
			continue;
		}

		if ( !info )
			break;

		switch ( item )
		{
		case isc_spb_sec_firstname:
			info->firstName = copyText();
			break;
		case isc_spb_sec_middlename:
			info->middleName = copyText();
			break;
		case isc_spb_sec_lastname:
			info->lastName = copyText();
			break;
		case isc_spb_sec_groupid:
			info->groupId = readNumber();
			break;
		case isc_spb_sec_userid:
			info->userId = readNumber();
			break;
		case isc_spb_sec_admin:
			readNumber();
			break;
		default:
			valid = false;	// the length of an unknown item is unknown too
		}
	}

	lengthRealOut = (int)( out - outBuffer );
	return info != NULL;
}

void CServiceManager::closeService()
{
	if ( svcHandle ) {

		ThrowStatusWrapper status( GDS->_status );

		try
		{
			svcHandle->detach( &status );
			svcHandle = nullptr;
		}
		catch( ... )
		{
			svcHandle->release();
			svcHandle = nullptr;
		}

		unloadShareLibrary();
	}
}

int	CServiceManager::getDriverBuildKey()
{
	return DRIVER_BUILD_KEY;
}

void CServiceManager::loadShareLibrary()
{
	const char *clientDefault = NULL;
	const char *client = properties->findValue( SETUP_CLIENT, NULL );

	if ( !client || !*client )
		client = NAME_CLIENT_SHARE_LIBRARY,
		clientDefault = NAME_DEFAULT_CLIENT_SHARE_LIBRARY;

	GDS = new CFbDll();
	if ( !GDS->LoadDll( client, clientDefault ) )
	{
		JString text;
		text.Format( "Unable to connect to data source: library '%s' failed to load", client );
		throw SQLEXCEPTION( -904, 335544375l, text );
	}
}

void CServiceManager::unloadShareLibrary()
{
	if ( GDS )
	{
		GDS->Release();
		GDS = NULL;
	}
}

void CServiceManager::addRef()
{
	++useCount;
}

int CServiceManager::release()
{
	int count = --useCount;

	if ( !count )
		delete this;

	return count;
}

}; // end namespace IscDbcLibrary
