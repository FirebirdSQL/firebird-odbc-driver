#ifdef _WINDOWS
#include <windows.h>
#endif

#include "OdbcJdbc.h"
#include "SafeEnvThread.h"

namespace OdbcJdbcLibrary {

#ifdef _WINDOWS
void * MutexEnvThread::mutexLockedLevelDll = NULL;
#endif
#ifdef _PTHREADS
pthread_mutex_t	MutexEnvThread::mutexLockedLevelDll;
#endif

MutexEnvThread iniMutexEnv;

}; // end namespace OdbcJdbcLibrary
