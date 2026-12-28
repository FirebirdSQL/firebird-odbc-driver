#include "IscDbc.h"
#include "SQLError.h"
#ifndef _WINDOWS
#include <dlfcn.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <string>
#include <vector>

using namespace Firebird;

namespace IscDbcLibrary {

namespace {

// Classifies a CLIENT= value for DLL loading:
//  - absolute: an absolute path (drive-rooted or UNC on Windows, / on Unix)
//  - bare:     a bare library name with no separators or drive letter
//  - relative: anything else (e.g. ..\x.dll, sub/x.dll)
// A relative path is looked for in the application's folder first, which is
// where embedded Firebird usually sits. Otherwise it is loaded as written, so
// that configurations from earlier versions keep working.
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

// The existing file at this path below the folder of the running executable,
// or "" when there is none or the form depends on the current drive.
std::string inApplicationFolder(const char* client)
{
#ifdef _WINDOWS
	if (client[0] == '\\' || client[0] == '/' || strchr(client, ':'))
		return "";

	std::vector<char> module(MAX_PATH);
	DWORD length;
	while ((length = GetModuleFileNameA(NULL, module.data(), (DWORD)module.size())) == module.size())
		module.resize(module.size() * 2);
	if (!length)
		return "";

	std::string path(module.data(), length);
	path.erase(path.find_last_of('\\') + 1);
	path += client;

	// LoadLibraryEx needs backslashes; this also folds "." and "..".
	std::vector<char> full(GetFullPathNameA(path.c_str(), 0, NULL, NULL) + 1);
	if (!GetFullPathNameA(path.c_str(), (DWORD)full.size(), full.data(), NULL))
		return "";
	const DWORD attributes = GetFileAttributesA(full.data());
	if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY))
		return "";
	return full.data();
#else
	std::vector<char> module(4096);
#ifdef __APPLE__
	uint32_t size = (uint32_t)module.size();
	if (_NSGetExecutablePath(module.data(), &size))
		return "";
	std::string path(module.data());
#else
	const ssize_t length = readlink("/proc/self/exe", module.data(), module.size());
	if (length <= 0 || (size_t)length == module.size())
		return "";
	std::string path(module.data(), length);
#endif
	path.erase(path.find_last_of('/') + 1);
	path += client;
	struct stat info;
	return stat(path.c_str(), &info) || S_ISDIR(info.st_mode) ? "" : path;
#endif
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
	std::string resolved;
	if (client && *client && !isAbsoluteClientPath(client) && !isBareClientName(client))
	{
#ifdef _WINDOWS
		// Windows never loads "C:name.dll", so say why.
		if (client[1] == ':' && !strpbrk(client + 2, "\\/"))
			throw SQLEXCEPTION( SQLError::Format, RUNTIME_ERROR,
				"Unable to connect to data source: client library path '%s' has a drive letter but no folder; add the folder, or remove the drive letter",
				client );
#endif
		resolved = inApplicationFolder(client);
		if (!resolved.empty())
			client = resolved.c_str();
	}

	// The driver cannot work without fb_get_master_interface. A library that
	// lacks it, such as an old gds32.dll, must not hide a usable default one.
	const char* unsuitable = nullptr;
	for ( const char* name : { client, clientDef } )
	{
		if ( !name )
			continue;
#ifdef _WINDOWS
		_Handle = LoadLibraryEx (name, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
		if ( !_Handle )
			continue;
		if ( GetProcAddress (_Handle, "fb_get_master_interface") )
			break;
		FreeLibrary (_Handle);
#else
		_Handle = dlopen (name, RTLD_NOW);
		if ( !_Handle )
		{
			if ( name == clientDef )
				fputs (dlerror(), stderr);
			continue;
		}
		if ( dlsym (_Handle, "fb_get_master_interface") )
			break;
		dlclose (_Handle);
#endif
		_Handle = NULL;
		unsuitable = name;
	}

	if ( !_Handle && unsuitable )
		throw SQLEXCEPTION( SQLError::Format, RUNTIME_ERROR,
			"Unable to connect to data source: library '%s' does not export the required entry point 'fb_get_master_interface'",
			unsuitable );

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
	__ENTRYPOINT_OOAPI(sqlstate);

	_master = _get_master_interface();
	_prov   = _master->getDispatcher();
	_status = _master->getStatus();

	return true;
}

// Firebird knows the SQLSTATE of each of its errors. Two are less exact than ODBC wants
SqlState CFbDll::getSqlState( const ISC_STATUS* statusVector )
{
	const ISC_STATUS dynIndexNotFound = 336068656;	// DYN 48, not in iberror.h

	SqlState state;
	if ( !_sqlstate )
		return state;
	_sqlstate( state.text, statusVector );

	if ( statusVector[1] != isc_no_meta_update )
		return state;

	ISC_STATUS code = 0;
	for ( const ISC_STATUS* p = statusVector; *p != isc_arg_end; p += *p == isc_arg_cstring ? 3 : 2 )
		if ( *p == isc_arg_gds )
		{
			code = p[1];
			if ( code == dynIndexNotFound )
				strcpy( state.text, "42S12" );
		}
		// ALTER TABLE ... ADD finds an existing column by the key of the system table. Firebird 6
		// names it with its schema: "SYSTEM"."RDB$RELATION_FIELDS"
		else if ( *p == isc_arg_string && code == isc_unique_key_violation && strstr( (const char*)p[1], "RDB$RELATION_FIELDS" ) )
			strcpy( state.text, "42S21" );

	return state;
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
