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

//  
// ListParamTransaction.h: interface for the ListParamTransaction class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(_ListParamTransaction_H_)
#define _ListParamTransaction_H_

#include <string.h>
#include "Mlist.h"

#ifdef _WINDOWS
#ifndef strcasecmp

#if _MSC_VER >= 1400 // VC80 and later
#define strcasecmp		_stricmp
#define strncasecmp		_strnicmp
#else
#define strcasecmp		stricmp
#define strncasecmp		strnicmp
#endif // _MSC_VER >= 1400

#endif // strcasecmp
#endif

namespace IscDbcLibrary {

class CNodeParamTransaction
{
public:
	char nameUnique[32] = {};
	int lengthNameUnique = 0;
	char nameTransaction[32] = {};
	int lengthNameTransaction = 0;
	std::vector<char> tpbBuffer;
	bool autoCommit = false;
	int lockTimeout = 0;

	void setTpbBuffer(const char* data, int length)
	{
		if (length < 0 || (!data && length)) throw std::invalid_argument("Invalid transaction buffer");
		if (length) tpbBuffer.assign(data, data + length);
		else tpbBuffer.clear();
	}
	int getMaxLengthName() { return 31; }
};

class CParamTransactionComparator
{
public:
	static int compare(const CNodeParamTransaction *a, const CNodeParamTransaction *b) 
	{
		if ( a->lengthNameUnique )
		{
			if ( a->lengthNameUnique < b->lengthNameUnique ) return -1;
			else if ( a->lengthNameUnique > b->lengthNameUnique ) return 1;
			int ret = strncasecmp ( a->nameUnique, b->nameUnique, a->lengthNameUnique );
			if ( ret )
				return ret;
		}

	    if ( a->lengthNameTransaction < b->lengthNameTransaction ) return -1;
	    else if ( a->lengthNameTransaction > b->lengthNameTransaction ) return 1;
	    return strncasecmp ( a->nameTransaction, b->nameTransaction, a->lengthNameTransaction );
	}
};

typedef MList<CNodeParamTransaction, CParamTransactionComparator> ListParamTransaction;

}; // end namespace IscDbcLibrary

#endif // !defined(_ListParamTransaction_H_)
