#include "IscDbc.h"
#include "SQLError.h"
#ifndef _WINDOWS
#include <dlfcn.h>
#include <stdio.h>
#endif

using namespace Firebird;

namespace IscDbcLibrary {

namespace {

// Classifies a CLIENT= value for DLL loading:
//  - absolute: an absolute path (drive-rooted or UNC on Windows, / on Unix)
//  - bare:     a bare library name with no separators or drive letter
//  - relative: anything else (e.g. ..\x.dll, sub/x.dll, C:x.dll, \x.dll)
// Relative paths are rejected so the driver never loads a DLL from the
// current directory or search path that could be hijacked.
bool isAbsoluteClientPath(const char* client)
{
	if (!client || !*client)
		return false;

#ifdef _WINDOWS
	// Drive-rooted absolute path: X:\... or X:/...
	if (client[1] == ':')
	{
		const char c = client[0];
		const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
		return letter && (client[2] == '\\' || client[2] == '/');
	}
	// UNC path: \\server\share\... (Windows also accepts forward slashes)
	return (client[0] == '\\' || client[0] == '/') &&
		(client[1] == '\\' || client[1] == '/');
#else
	return client[0] == '/';
#endif
}

bool isBareClientName(const char* client)
{
	if (!client || !*client)
		return false;

	for (const char* p = client; *p; ++p)
	{
#ifdef _WINDOWS
		if (*p == '\\' || *p == '/' || *p == ':')
			return false;
#else
		if (*p == '/')
			return false;
#endif
	}
	return true;
}

} // anonymous namespace

CFbDll::CFbDll() :
	_isMsAccess{ detectMsAccess() },
	_master{nullptr},
	_prov{nullptr},
	_status{nullptr}
{ 
	_Handle = NULL;
}

CFbDll::~CFbDll() 
{ 
	Release();
}

bool CFbDll::LoadDll (const char * client, const char * clientDef)
{
	// Reject a relative CLIENT= path. An absolute path or a bare library
	// name is accepted; a relative path (with separators or a drive but not
	// absolute) is refused with a clear error and never falls back to another
	// library.
	if (client && *client && !isAbsoluteClientPath(client) && !isBareClientName(client))
	{
		throw SQLEXCEPTION( RUNTIME_ERROR,
			"Unable to connect to data source: client library path '%s' is a relative path and is not allowed; use an absolute path or a bare library name",
			client );
	}

#ifdef _WINDOWS
	_Handle = LoadLibraryEx (client, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
	if ( !_Handle && clientDef )
		_Handle = LoadLibraryEx (clientDef, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
#else
	_Handle = dlopen (client, RTLD_NOW);
	if ( !_Handle && clientDef ) {
		_Handle = dlopen (clientDef, RTLD_NOW);
		if ( !_Handle )
			fputs (dlerror(), stderr);
	}
#endif
	if ( !_Handle )
		return false;

	_CFbDllVersion = 12;

#ifdef _WINDOWS
#define __ENTRYPOINT(X) _##X = (X*)GetProcAddress(_Handle, "isc_"#X)
#define __ENTRYPOINT_OOAPI(X) _##X = (X*)GetProcAddress(_Handle, "fb_"#X)
#else
#define __ENTRYPOINT(X) _##X = (X*)dlsym(_Handle, "isc_"#X)
#define __ENTRYPOINT_OOAPI(X) _##X = (X*)dlsym(_Handle, "fb_"#X)
#endif					

	__ENTRYPOINT(create_database);
	__ENTRYPOINT(attach_database);
	__ENTRYPOINT(detach_database);
	__ENTRYPOINT(drop_database);
	__ENTRYPOINT(database_info);
	__ENTRYPOINT(open_blob2);
	__ENTRYPOINT(create_blob);
	__ENTRYPOINT(create_blob2);
	__ENTRYPOINT(close_blob);
	__ENTRYPOINT(cancel_blob);
	__ENTRYPOINT(get_segment);
	__ENTRYPOINT(put_segment);
	__ENTRYPOINT(blob_info);

	__ENTRYPOINT(array_get_slice);
	__ENTRYPOINT(array_put_slice);
	__ENTRYPOINT(array_lookup_bounds);

	__ENTRYPOINT(vax_integer);
	__ENTRYPOINT(start_transaction);
	__ENTRYPOINT(sqlcode);
	__ENTRYPOINT(sql_interprete);
	__ENTRYPOINT(interprete);
	__ENTRYPOINT(que_events);
	__ENTRYPOINT(cancel_events);
	__ENTRYPOINT(wait_for_event);
	__ENTRYPOINT(start_multiple);
	__ENTRYPOINT(commit_transaction);
	__ENTRYPOINT(commit_retaining);
	__ENTRYPOINT(rollback_transaction);
	__ENTRYPOINT(rollback_retaining);
	__ENTRYPOINT(prepare_transaction2);
	__ENTRYPOINT(dsql_execute_immediate);
	__ENTRYPOINT(dsql_allocate_statement);
	__ENTRYPOINT(dsql_describe);
	__ENTRYPOINT(dsql_describe_bind);
	__ENTRYPOINT(dsql_prepare);
	__ENTRYPOINT(dsql_execute);
	__ENTRYPOINT(dsql_execute2);
	__ENTRYPOINT(dsql_fetch);
	__ENTRYPOINT(dsql_free_statement);
	__ENTRYPOINT(dsql_set_cursor_name);
	__ENTRYPOINT(dsql_sql_info);
	__ENTRYPOINT(decode_date);
	__ENTRYPOINT(encode_date);
	__ENTRYPOINT(add_user);
	__ENTRYPOINT(modify_user);
	__ENTRYPOINT(delete_user);

	__ENTRYPOINT(service_attach);
	__ENTRYPOINT(service_detach);
	__ENTRYPOINT(service_start);
	__ENTRYPOINT(service_query);
	__ENTRYPOINT(decode_sql_date);
	__ENTRYPOINT(decode_sql_time);
	__ENTRYPOINT(decode_timestamp);
	__ENTRYPOINT(encode_sql_date);
	__ENTRYPOINT(encode_sql_time);
	__ENTRYPOINT(encode_timestamp);
	__ENTRYPOINT(print_blr);

	/* OOAPI */
	__ENTRYPOINT_OOAPI(get_master_interface);
	__ENTRYPOINT_OOAPI(get_transaction_handle);
	__ENTRYPOINT_OOAPI(get_database_handle);

	// The OOAPI bootstrap entry point is required: calling a null function
	// pointer would crash. Report a clear error instead.
	if ( !_get_master_interface )
	{
#ifdef _WINDOWS
		FreeLibrary(_Handle);
#else
		dlclose(_Handle);
#endif
		_Handle = NULL;
		throw SQLEXCEPTION( RUNTIME_ERROR,
			"Unable to connect to data source: library '%s' does not export the required entry point 'fb_get_master_interface'",
			client );
	}

	_master = _get_master_interface();
	_prov   = _master->getDispatcher();
	_status = _master->getStatus();

	return true;
}

void CFbDll::Release(void)
{
	if( _prov ) {

		CheckStatusWrapper status( _status );
		try {
			//TODO: for some reasons this code doesnt't work properly
			//_prov->shutdown( &status, 0, fb_shutrsn_app_stopped );
		} catch ( ... ) {
			//TODO: some logging?..
		}

		_master->getPluginManager()->releasePlugin( _prov );
		_prov = nullptr;
	}

	if( _status ) {
		_status->dispose();
		_status = nullptr;
	}

	_master = nullptr;

//  Do not remove the comment!!!
//  OdbcFb this intermediate link

	if ( _Handle )
#ifdef _WINDOWS
		FreeLibrary(_Handle);
#else
		dlclose (_Handle);
#endif

	_Handle = NULL;
}

}; // end namespace IscDbcLibrary
