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
 *  Copyright (c) 2003 Vladimir Tsvigun
 *  All Rights Reserved.
 */

// Mlist.h
//
//////////////////////////////////////////////////////////////////////

#if !defined(_MLIST_H_)
#define _MLIST_H_

#include <climits>
#include <stdexcept>
#include <vector>

namespace IscDbcLibrary {

// Template for default value comparsion
template <typename T>
class DefaultComparator 
{
public:
	static int compare(const T *a, const T *b) 
	{
	    return 1;
	}
};

template <class T, typename Cmp = DefaultComparator<T> >
class MList
{
	std::vector<T> rows;
	int rowActive = 0;

	// Return the existing index or the complement of the insertion position.
	int locate(const T* key) const
	{
		if (!key) throw std::invalid_argument("Missing list key");
		int first = 0;
		int last = GetCount();
		while (first < last)
		{
			const int mid = first + (last - first) / 2;
			const int cmp = Cmp::compare(key, &rows[mid]);
			if (cmp == 0) return mid;
			if (cmp < 0) last = mid;
			else first = mid + 1;
		}
		return ~first;
	}

public:
	explicit MList(int cache = 50)
	{
		if (cache < 0) throw std::invalid_argument("Negative list capacity");
		rows.reserve(cache);
	}

	MList(const MList&) = delete;
	MList& operator=(const MList&) = delete;

	void clear()
	{
		rows.clear();
		rowActive = 0;
	}

	void removeAll() { clear(); }
	T* GetRoot() { return rows.empty() ? nullptr : rows.data(); }
	int GetCount() const { return static_cast<int>(rows.size()); }
	T& operator[](int pos) { return rows.at(pos); }

	T& operator()(int pos)
	{
		if (pos < 0 || pos == INT_MAX) throw std::out_of_range("Invalid list index");
		if (pos >= GetCount()) rows.resize(static_cast<size_t>(pos) + 1);
		return rows[pos];
	}

	T* GetHeadPosition(int pos = 0)
	{
		if (pos < 0 || pos >= GetCount()) return nullptr;
		rowActive = pos;
		return &rows[pos];
	}

	T* GetNext()
	{
		if (rowActive + 1 >= GetCount()) return nullptr;
		return &rows[++rowActive];
	}

	int SearchAndInsert(const T* key)
	{
		const int index = locate(key);
		if (index < 0)
		{
			if (GetCount() == INT_MAX) throw std::length_error("List capacity exceeded");
			// The caller fills this slot. Construct it before reporting success.
			rows.emplace(rows.begin() + ~index);
		}
		return index;
	}

	int Search(const T* key) const
	{
		const int index = locate(key);
		return index < 0 ? -1 : index;
	}
};

} // namespace IscDbcLibrary

#endif // !defined(_MLIST_H_)
