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

#if !defined(_MAIN_H_INCLUDED_)
#define _MAIN_H_INCLUDED_

void trace (const char *msg);

#ifdef _WINDOWS
#define OUTPUT_MONITOR_EXECUTING(msg)  OutputDebugString(msg"\n");
#else
#define OUTPUT_MONITOR_EXECUTING(msg)
#endif

#ifdef DEBUG
#define TRACE(msg)		trace (msg"\n")
#else
#ifdef __MONITOR_EXECUTING
#define TRACE(msg)		OUTPUT_MONITOR_EXECUTING(msg)
#else
#define TRACE(msg)		
#endif
#endif

// A driver manager checks handles itself, but a program can also call the driver directly
#define CHECK_HANDLE(arg)		if ( !(arg) ) return SQL_INVALID_HANDLE

// Each of these returns from the function if the handle is null, and then locks.

#if(DRIVER_LOCKED_LEVEL == DRIVER_LOCKED_LEVEL_ENV)

#define GUARD					SafeDllThread wt
#define GUARD_ENV(arg)			CHECK_HANDLE(arg); GUARD
#define GUARD_HSTMT(arg)		CHECK_HANDLE(arg); GUARD
#define GUARD_HDBC(arg)			CHECK_HANDLE(arg); GUARD
#define GUARD_HDESC(arg)		CHECK_HANDLE(arg); GUARD
#define GUARD_HTYPE(arg,arg1)	CHECK_HANDLE(arg); GUARD

#elif(DRIVER_LOCKED_LEVEL == DRIVER_LOCKED_LEVEL_CONNECT)

#define GUARD					SafeDllThread wt
#define GUARD_ENV(arg)			CHECK_HANDLE(arg); SafeEnvThread wt((OdbcEnv*)arg)
#define GUARD_HSTMT(arg)		CHECK_HANDLE(arg); SafeConnectThread wt(((OdbcStatement*)arg)->connection)
#define GUARD_HDBC(arg) 		CHECK_HANDLE(arg); SafeConnectThread wt((OdbcConnection*)arg)
#define GUARD_HDESC(arg)		CHECK_HANDLE(arg); SafeConnectThread wt(((OdbcDesc*)arg)->connection)
#define GUARD_HTYPE(arg,arg1)	CHECK_HANDLE(arg); SafeConnectThread wt(							\
									arg1==SQL_HANDLE_DBC ? (OdbcConnection*)arg:					\
									arg1==SQL_HANDLE_STMT ? ((OdbcStatement*)arg)->connection:		\
									arg1==SQL_HANDLE_DESC ? ((OdbcDesc*)arg)->connection : NULL )

#else

#define GUARD
#define GUARD_ENV(arg)			CHECK_HANDLE(arg)
#define GUARD_HSTMT(arg)		CHECK_HANDLE(arg)
#define GUARD_HDBC(arg)			CHECK_HANDLE(arg)
#define GUARD_HDESC(arg)		CHECK_HANDLE(arg)
#define GUARD_HTYPE(arg,arg1)	CHECK_HANDLE(arg)

#endif

#endif // !defined(_MAIN_H_INCLUDED_)
