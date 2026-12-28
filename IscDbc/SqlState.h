#ifndef __SQLSTATE_H
#define __SQLSTATE_H

namespace IscDbcLibrary {

// The SQLSTATE that Firebird gives an error. "" if there is none
struct SqlState
{
	char	text[6] = "";
};

}; // end namespace IscDbcLibrary

#endif
