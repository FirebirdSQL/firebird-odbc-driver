/*
 *  C types of the Firebird ODBC driver, for programs that use ODBC 3.8.
 *
 *  They hold values of Firebird 4 and later that no C type of ODBC can hold without
 *  loss. Include this file after sql.h and sqlext.h. It needs nothing else, and works
 *  in C and C++.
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
 */

#ifndef FIREBIRD_ODBC_H
#define FIREBIRD_ODBC_H

/* C types. ODBC reserves 0x4000 to 0x7FFF for drivers. */
#define SQL_C_FB_INT128			0x4001	/* SQL_FB_INT128_STRUCT */
#define SQL_C_FB_DECFLOAT		0x4002	/* SQL_FB_DECFLOAT_STRUCT */
#define SQL_C_FB_TIME_TZ		0x4003	/* SQL_FB_TIME_TZ_STRUCT */
#define SQL_C_FB_TIMESTAMP_TZ	0x4004	/* SQL_FB_TIMESTAMP_TZ_STRUCT */

/* INT128, and NUMERIC and DECIMAL with up to 38 digits.
   The value is (high * 2^64 + low) / 10^scale, in two's complement.
   1.23 has low 123, high 0 and scale 2. */
typedef struct tagSQL_FB_INT128_STRUCT
{
	SQLUBIGINT		low;
	SQLBIGINT		high;
	SQLSMALLINT		scale;			/* 0 to 38 */
} SQL_FB_INT128_STRUCT;

/* Values of SQL_FB_DECFLOAT_STRUCT.kind */
#define SQL_FB_DECFLOAT_FINITE		0
#define SQL_FB_DECFLOAT_INFINITY	1
#define SQL_FB_DECFLOAT_NAN			2
#define SQL_FB_DECFLOAT_SNAN		3

/* DECFLOAT(16) and DECFLOAT(34).
   The value is (high * 2^64 + low) * 10^exponent, negative if sign is 1.
   1.50 has low 150, high 0 and exponent -2. */
typedef struct tagSQL_FB_DECFLOAT_STRUCT
{
	SQLUBIGINT		low;
	SQLUBIGINT		high;
	SQLINTEGER		exponent;
	SQLSMALLINT		sign;			/* 0 or 1 */
	SQLSMALLINT		kind;			/* SQL_FB_DECFLOAT_... */
} SQL_FB_DECFLOAT_STRUCT;

/* Room for the name of a time zone and its terminator */
#define SQL_FB_TIME_ZONE_SIZE	64

/* TIME WITH TIME ZONE. The time is the local time in the zone. */
typedef struct tagSQL_FB_TIME_TZ_STRUCT
{
	SQLUSMALLINT	hour;
	SQLUSMALLINT	minute;
	SQLUSMALLINT	second;
	SQLUINTEGER		fraction;		/* billionths of a second, Firebird stores 4 digits */
	SQLCHAR			timezone[SQL_FB_TIME_ZONE_SIZE];	/* "Europe/Berlin" or "+02:00" */
} SQL_FB_TIME_TZ_STRUCT;

/* TIMESTAMP WITH TIME ZONE. Date and time are the local ones in the zone. */
typedef struct tagSQL_FB_TIMESTAMP_TZ_STRUCT
{
	SQLSMALLINT		year;
	SQLUSMALLINT	month;
	SQLUSMALLINT	day;
	SQLUSMALLINT	hour;
	SQLUSMALLINT	minute;
	SQLUSMALLINT	second;
	SQLUINTEGER		fraction;		/* billionths of a second, Firebird stores 4 digits */
	SQLCHAR			timezone[SQL_FB_TIME_ZONE_SIZE];	/* "Europe/Berlin" or "+02:00" */
} SQL_FB_TIMESTAMP_TZ_STRUCT;

#endif /* FIREBIRD_ODBC_H */
