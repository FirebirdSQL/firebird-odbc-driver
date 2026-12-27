// The C types of FirebirdOdbc.h and their text form.
//
// Firebird sends and takes these values as text, see SetCompatBind in README.md. The
// text is exact, and it doesn't depend on the version of the client library.

#ifndef _FIREBIRDTYPES_H_
#define _FIREBIRDTYPES_H_

#include <string>
#include "OdbcJdbc.h"
#include "FirebirdOdbc.h"

namespace OdbcJdbcLibrary {

// The size of a value of this C type, 0 if it isn't one of FirebirdOdbc.h
int getFirebirdTypeSize( int cType );

// Each returns NULL or the SQLSTATE of the problem
const char * textToFirebirdType( int cType, const char * text, int length, void * value );
const char * firebirdTypeToText( int cType, const void * value, std::string & text );

}; // end namespace OdbcJdbcLibrary

#endif
