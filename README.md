# firebird-odbc-driver

Firebird ODBC driver for Firebird 3.0 and later.

[![Build and Test](https://github.com/FirebirdSQL/firebird-odbc-driver/actions/workflows/build-and-test.yml/badge.svg)](https://github.com/FirebirdSQL/firebird-odbc-driver/actions/workflows/build-and-test.yml)

## Downloads

Download the latest release from the [GitHub Releases](https://github.com/FirebirdSQL/firebird-odbc-driver/releases) page.

| Platform | Files |
|----------|-------|
| Windows x64 | `.msi` installer, `.zip` archive |
| Linux x64 and arm64 | `.tar.gz` archive, see [below](#linux-systems) |
| macOS 12 and later, Apple silicon (arm64) | `.tar.gz` archive |

### Linux systems

The Linux packages need glibc 2.38 and the C++ library of GCC 13.1 or later. They are checked on Ubuntu 24.04 and 26.04, Debian 13 and AlmaLinux 10, which is compatible with RHEL 10. unixODBC has to be installed.

On older systems the driver manager reports that it can't open the library. On Ubuntu 22.04 and Debian 12, use version 3.6.0, the last one with packages for them, or [build the driver](#build-from-sources) there. On RHEL 9 the packages of 3.6.0 don't load either, so it has to be built.

### Installing on macOS

There is no package for Macs with an Intel processor. The driver can be [built](#building) on them, but this isn't tested.

The driver needs [unixODBC](https://www.unixodbc.org/) from [Homebrew](https://brew.sh/) and the [Firebird](https://firebirdsql.org/en/downloads/) client library:

```bash
brew install unixodbc
sudo mkdir -p /usr/local/lib/odbc
sudo cp libOdbcFb.dylib /usr/local/lib/odbc/
sudo xattr -c /usr/local/lib/odbc/libOdbcFb.dylib   # it is not notarized by Apple
odbcinst -i -d -f odbcinst.ini.sample
```

The client library of the official Firebird installer is found automatically. For any other, set `CLIENT` to its full path.

**Firebird 5.0.4 has to be repaired first.** Its libraries for macOS do not find each other when a program other than Firebird loads them, so the driver cannot connect. The next release, 5.0.5, corrects this. Until then, run these commands after installing Firebird (they need Apple's command line tools, `xcode-select --install`):

```bash
cd /Library/Frameworks/Firebird.framework/Resources
sudo install_name_tool -change @rpath/lib/libtommath.dylib @loader_path/libtommath.dylib lib/libfbclient.dylib
for f in plugins/*.dylib intl/*.dylib; do
  sudo install_name_tool -add_rpath @loader_path/.. "$f"
done
sudo codesign --force --sign - lib/libfbclient.dylib plugins/*.dylib intl/*.dylib
```



## Connection String Parameters

### Required Parameters

| Parameter | Aliases | Description | Example |
|-----------|---------|-------------|---------|
| **DRIVER** | - | ODBC driver name | `Firebird ODBC Driver` |
| **DBNAME** | DATABASE | Database path or alias | `localhost:C:\data\mydb.fdb` |

### Authentication Parameters

| Parameter | Aliases | Description | Default |
|-----------|---------|-------------|---------|
| **UID** | USER | Database username | (none) |
| **PWD** | PASSWORD | Database password | (none) |
| **ROLE** | - | SQL role to assume | (none) |

### Optional Parameters

| Parameter | Aliases | Description | Values | Default |
|-----------|---------|-------------|--------|---------|
| **DSN** | - | Data source name | Any valid DSN | (none) |
| **CHARSET** | - | Character set for connection | `UTF8`, `WIN1252`, `ISO8859_1`, `NONE`, etc. | `NONE` |
| **CLIENT** | - | Path to Firebird client library | Absolute path, library name, or relative path (looked for next to the application first) | (auto-detect) |
| **DIALECT** | - | SQL dialect | `1` or `3` | `3` |
| **READONLY** | - | Read-only transaction mode | `Y` or `N` | `N` |
| **NOWAIT** | - | No-wait lock resolution | `Y` or `N` | `N` |
| **TIMEOUT** | - | Connection timeout (seconds) | Integer | `0` (disabled) |
| **QUOTED** | QUOTEDIDENTIFIER | Enable quoted identifiers | `Y` or `N` | `Y` |
| **SENSITIVE** | SENSITIVEIDENTIFIER | Case-sensitive identifiers | `Y` or `N` | `N` |
| **AUTOQUOTED** | AUTOQUOTEDIDENTIFIER | Auto-quote identifiers | `Y` or `N` | `N` |
| **USESCHEMA** | USESCHEMAIDENTIFIER | Schema handling mode | `0`, `1`, `2` | `0` |
| **LOCKTIMEOUT** | - | How long a transaction waits for a lock before the statement fails with SQLSTATE `40001`. Not used with `NOWAIT=Y` | Seconds, up to 32767 | `0` (no limit) |
| **SAFETHREAD** | - | Thread-safe operations | `Y` or `N` | `Y` |
| **PAGESIZE** | - | Database page size (creation only) | `4096`, `8192`, `16384` | `8192` |
| **ENABLECOMPATBIND** | - | Let the server convert the types of Firebird 4 and later that ODBC doesn't have, see [below](#types-of-firebird-4) | `Y` or `N` | `Y` |
| **SETCOMPATBIND** | - | How the server converts them. Used with `ENABLECOMPATBIND=Y` | Rules of `SET BIND` in braces | `{int128 to varchar;decfloat to legacy;time zone to legacy}` |
| **CONNSETTINGS** | - | SQL statements to execute after connecting, see [below](#connsettings) | SQL in braces | (none) |
| **COLUMNCHARSET** | - | Windows only: convert Unicode text by the character set of each column and blob, see [below](#columncharset) | `Y` or `N` | `N` |
| **ENABLEWIRECOMPRESSION** | - | Enable wire protocol compression | `Y` or `N` | `N` |

### Data Sources

The setup dialog on Windows writes the names that a data source needs. **In `odbc.ini`, some parameters have another name than in a connection string**, and the driver ignores those it doesn't know, without an error:

| Connection string | `odbc.ini` |
|---|---|
| `DBNAME` or `DATABASE` | `Dbname` |
| `UID` | `User` |
| `PWD` | `Password` |
| `CHARSET` | `CharacterSet` |
| `QUOTED` | `QuotedIdentifier` |
| `SENSITIVE` | `SensitiveIdentifier` |
| `AUTOQUOTED` | `AutoQuotedIdentifier` |
| `USESCHEMA` | `UseSchemaIdentifier` |
| `LOCKTIMEOUT` | `LockTimeoutWaitTransactions` |

The other parameters have the same name in both, but `TIMEOUT` and `PAGESIZE` are only read from a connection string. For example:

```ini
[mydb]
Driver = Firebird ODBC Driver
Dbname = localhost:/data/mydb.fdb
User = SYSDBA
CharacterSet = UTF8
```

A connection string can use a data source and add to it, with the names of the table above: `DSN=mydb;CHARSET=UTF8;PWD=...`. If both set a parameter, the connection string wins.

### Parameter Details

#### DBNAME / DATABASE
Specifies the database location. Supports multiple formats:

- **Local**: `C:\data\mydb.fdb` or `/var/lib/firebird/mydb.fdb`
- **Remote**: `servername:/path/to/db.fdb` or `servername:C:\path\to\db.fdb`
- **TCP/IP with IP**: `192.168.1.100:/path/to/db.fdb`
- **Custom port**: `servername/3051:/path/to/db.fdb`
- **Alias**: `myalias` (defined in Firebird's `databases.conf`)

#### CONNSETTINGS
SQL statements that the driver executes after connecting, separated by semicolons:

    ConnSettings={SET TIME ZONE 'UTC'; SET BIND OF DECFLOAT TO VARCHAR}

- Each statement has its own transaction, which is committed. If one fails, connecting fails too, and what the earlier ones have committed stays.
- `EXECUTE BLOCK` contains semicolons itself, so it has to be the last statement: `ConnSettings={EXECUTE BLOCK AS DECLARE X INTEGER; BEGIN X = RDB$SET_CONTEXT('USER_SESSION', 'TENANT', '7'); END}`
- `COMMIT`, `ROLLBACK` and `SET TRANSACTION` are refused, and the text can't contain a `}`.
- When a connection pool gives the connection to its next user, the statements are executed again, because the reset has undone them.

#### CLIENT
Names the Firebird client library to load:

- **Absolute path** (recommended): `C:\Firebird\fbclient.dll` or `/opt/firebird/lib/libfbclient.so`
- **Library name**: searched for by the operating system
- **Relative path**: looked for in the folder of the application first. If it is not there, it is loaded as written, which can find it in the current directory.

The library runs inside the application, so do not accept connection strings or file DSNs from untrusted sources.

#### CHARSET
Sets the character encoding for the connection. Common values:
- `UTF8` - Unicode (recommended for new programs)
- `WIN1252` - Western European (Windows)
- `WIN1251` - Cyrillic
- `ISO8859_1` - Latin-1
- `NONE` - No character set translation (default)

In `odbc.ini` this setting is called `CharacterSet`; `CHARSET` is ignored there, see [Data Sources](#data-sources).

Without `CHARSET`, the server passes text on as it is stored in each column. Programs that use the functions without `W` or `SQL_C_CHAR` get and send exactly these bytes. For `SQL_C_WCHAR`, the driver uses the character set of each `CHAR` or `VARCHAR` column and, on Linux and macOS, of each text blob, which the server reports. On Windows it only does so for columns with `UTF8` and `UNICODE_FSS`, and takes the code page of the system for the others and for blobs, unless [`COLUMNCHARSET=Y`](#columncharset) is set.

On Linux and macOS, version 3.6.0 and earlier stored and read `SQL_C_WCHAR` text in a text blob as UTF-8, whatever the character set of the blob. Such text in a blob with another character set, such as `WIN1252`, is now read as `Ã©` instead of `é`. Repair these rows once, after a backup, and only the affected ones: `UPDATE t SET b = CAST(CAST(b AS VARCHAR(8191) CHARACTER SET OCTETS) AS VARCHAR(8191) CHARACTER SET UTF8)`. This gives an error for texts of more than 8191 bytes; a program has to convert those.

Things to check before you set `CHARSET=UTF8` for a program that used `NONE`:
- A program that stored UTF-8 with `NONE` in a column with another character set, such as `WIN1252`, stored it wrongly without noticing. It now reads `Ã©` instead of `é`. Repair such rows once, after a backup, and only the affected ones: `UPDATE t SET c = CAST(CAST(c AS VARCHAR(10) CHARACTER SET OCTETS) AS VARCHAR(10) CHARACTER SET UTF8)`, with the length of the column. Until then, keep `NONE`.
- Columns with character set `NONE` are passed on as they are stored. Expressions that mix them with other text, such as `c || 'x'`, fail with `Malformed string` if they hold something other than UTF-8. Say what they hold: `CAST(c AS VARCHAR(10) CHARACTER SET WIN1252)`.
- The server sends at most 8191 characters per value in UTF8. Longer text from a `VARCHAR` with another character set gives an error, as does `CAST(... AS VARCHAR(8192))` without a character set. Use a `BLOB`, or a `CHARSET` with one byte per character.
- Text takes up to 4 bytes per character. Size `SQL_C_CHAR` buffers by `SQL_DESC_OCTET_LENGTH`, plus one, not by the number of characters.

`SQL_C_WCHAR` and the `...W` functions use UTF-16 on every platform and convert it to and from this character set. For columns and connections with `NONE`, that is the code page of the system on Windows, and elsewhere the character set of the locale, or UTF-8 if the program has set none. On Linux and macOS, and with `UTF8` also on Windows, text with characters that the character set doesn't have is refused with SQLSTATE `22018`.

#### COLUMNCHARSET
Only matters on Windows, and only for Unicode text: `SQL_C_WCHAR` and the `...W` functions, which .NET, Python, Excel and most newer programs use.

- `N` - The code page of Windows is used for every character set except `UTF8` and `UNICODE_FSS`, and for all blobs if `CHARSET` isn't set (default)
- `Y` - The character set of the column or blob is used, and that of the connection if `CHARSET` is set, as on Linux and macOS

| Without `CHARSET`, code page 1252 | `N` | `Y` |
|---|---|---|
| `Ж` in a `WIN1251` column or blob | is read as `Æ` | `Ж` |
| `é` in a `UTF8` blob | is read as `Ã©` | `é` |
| Writing `Ж` to a `WIN1252` column | stores `?` | error `22018` |

It is off by default because some databases hold text that doesn't match the declared character set, for example Russian text in a `WIN1252` column. On a Russian Windows that is read correctly with `N`, and becomes `Æ` with `Y`. So before you turn it on for an existing database, compare some texts beyond ASCII with both settings.

For new programs `CHARSET=UTF8` is still the better choice. It makes this setting unnecessary, because the server converts the text. Columns and blobs with character set `NONE` always use the code page. In a data source the setting is called `ColumnCharset`. The setup dialog doesn't show it, but keeps it.

#### DIALECT
SQL dialect controls parsing behavior:
- `3` - Modern Firebird/InterBase 6+ mode (recommended)
- `1` - InterBase 5 compatibility mode (deprecated)

#### USESCHEMA
Controls schema name handling:
- `0` - Set NULL for SCHEMA field (default)
- `1` - Remove SCHEMA from SQL queries
- `2` - Use full SCHEMA support

#### QUOTED / SENSITIVE / AUTOQUOTED
Identifier handling options:
- **QUOTED=Y**: Allows quoted identifiers (e.g., `"MyTable"`)
- **SENSITIVE=Y**: Makes identifiers case-sensitive
- **AUTOQUOTED=Y**: Automatically quotes all identifiers

#### SAFETHREAD
- `Y` - Enable thread-safe connection handling (default, recommended)
- `N` - Disable thread safety (use only in single-threaded apps)



### Parameter arrays

With Firebird 4 and later, client and server, the driver sends the sets of a parameter array (`SQL_ATTR_PARAMSET_SIZE`) for an `INSERT`, `UPDATE` or `DELETE` together instead of one by one. This saves most of the time over a network. If a set fails, the sets before it are kept and the ones after it are not executed. With autocommit on, the array is committed once, at its end.

Arrays with BLOB or array columns, with data-at-execution parameters, with `RETURNING`, and for stored procedures are executed set by set.

### GUIDs

Firebird has no type for GUIDs and stores them in `BINARY(16)`, before Firebird 4 `CHAR(16) CHARACTER SET OCTETS`. `SQLGetTypeInfo` returns that name for `SQL_GUID`. The driver reports these columns as `SQL_BINARY`, because not every 16 bytes are a GUID, but programs can read and write them as `SQL_C_GUID`. This also works with columns that contain the text of a GUID. The order of the bytes is that of `GEN_UUID()` and `UUID_TO_CHAR()`.

### Types of Firebird 4

ODBC has no types for `INT128`, `DECFLOAT`, and `TIME` and `TIMESTAMP` with a time zone. By default, programs get `INT128` (also `NUMERIC` and `DECIMAL` with more than 18 digits) as text, `DECFLOAT` as `DOUBLE PRECISION`, which rounds it, and the types with a time zone without the zone.

To get the exact values, connect with

    SetCompatBind={int128 to varchar;decfloat to varchar;time zone to varchar}

`SQLGetTypeInfo` lists these types only for programs that use ODBC 3.8, with the type that they are converted to.

All these columns and parameters are then `SQL_VARCHAR`, for example `1.50E-20` or `2024-10-27 02:30:00.1234 Europe/Berlin`. Programs that use ODBC 3.8 (`SQL_OV_ODBC3_80`) can also exchange them as numbers and dates, with the C types in [FirebirdOdbc.h](FirebirdOdbc.h):

| C type | Structure | For |
|--------|-----------|-----|
| `SQL_C_FB_INT128` | `SQL_FB_INT128_STRUCT` | `INT128`, and `NUMERIC` and `DECIMAL` with more than 18 digits |
| `SQL_C_FB_DECFLOAT` | `SQL_FB_DECFLOAT_STRUCT` | `DECFLOAT(16)` and `DECFLOAT(34)` |
| `SQL_C_FB_TIME_TZ` | `SQL_FB_TIME_TZ_STRUCT` | `TIME WITH TIME ZONE` |
| `SQL_C_FB_TIMESTAMP_TZ` | `SQL_FB_TIMESTAMP_TZ_STRUCT` | `TIMESTAMP WITH TIME ZONE` |

They work with `SQLBindCol`, `SQLGetData`, `SQLBindParameter` (with `SQL_VARCHAR` as SQL type) and descriptors, also for arrays. If the server would round the value or drop the zone, the driver refuses the C type with SQLSTATE `07006`. When clocks are set back, an hour occurs twice. The text of Firebird doesn't tell which one is meant, so use an offset such as `+01:00` where that matters.

The driver's own attributes and information types with older numbers (180 to 182, 201 to 203 and 11997 to 11999) keep these numbers.

### Cancelling and time limits

- `SQLCancel`, called from another thread, stops what its statement is doing on the server: an execution as well as a fetch. The interrupted call returns `HY008`. Other statements of the connection are not affected. `SQLCancelHandle` does the same for a statement; for a connection it succeeds and stops nothing, because a commit or rollback is never interrupted.
- Large output values of a procedure can be read in parts (ODBC 3.8). Bind the parameter with `SQL_PARAM_OUTPUT_STREAM` and a token of your choice instead of a buffer. `SQLExecute` then returns `SQL_PARAM_DATA_AVAILABLE`, `SQLParamData` tells which parameter is available, and `SQLGetData` reads it. With autocommit, the call is committed after the last parameter, or when the program gives up the rest with `SQLCancel` or `SQLMoreResults`. Arrays of parameters cannot be streamed.
- `SQL_ATTR_QUERY_TIMEOUT` limits, in seconds, how long a single call such as `SQLExecute` or `SQLFetch` may take. A call that takes longer returns `HYT00`. Time that the application spends between two calls doesn't count. The default is 0, no limit.
- `SQL_ATTR_CONNECTION_TIMEOUT` is such a limit for all statements of a connection. If both are set, the shorter one counts. A call that takes longer returns `HYT01`. Neither limit helps if the server can no longer be reached.

The transaction stays usable in both cases. With autocommit off, commit or roll back what was done before.

### Asynchronous execution

With `SQL_ATTR_ASYNC_ENABLE` set to `SQL_ASYNC_ENABLE_ON`, for a statement or for all statements of a connection, a function returns `SQL_STILL_EXECUTING` if its work isn't done within about a millisecond. Call the same function again until it returns something else. The driver does the work in a thread of its own, one for each such statement.

- On Windows this applies to all functions of a statement that can wait for the server. With unixODBC it applies to `SQLPrepare`, `SQLExecute`, `SQLExecDirect`, `SQLGetTypeInfo` and the catalog functions. The others, such as `SQLFetch`, wait until they are done, because unixODBC loses track of the statement after them.
- An execution with parameters that are sent or read in parts (`SQL_DATA_AT_EXEC`, `SQL_PARAM_OUTPUT_STREAM`) also waits with unixODBC.
- `SQLCancel` and the time limits work as usual. Go on calling the function after `SQLCancel`: it returns `HY008` when the work has stopped.
- Until the function is done, other functions of the statement and of its connection, such as `SQLEndTran` and `SQLDisconnect`, return `HY010`. Bound buffers must stay valid.
- A connection does one thing at a time. Other statements of the connection wait, and their order isn't fixed. Use several connections to work in parallel.

On Windows, programs of ODBC 3.8 can also connect, disconnect, and commit or roll back this way. They set `SQL_ATTR_ASYNC_DBC_FUNCTIONS_ENABLE` to `SQL_ASYNC_DBC_ENABLE_ON` for the connection, before or after connecting. unixODBC can't do this, so the driver refuses it there with `HY114`.

- It applies to `SQLConnect`, `SQLDriverConnect` without a dialog, `SQLBrowseConnect`, `SQLDisconnect`, and `SQLEndTran` for a connection. `SQLSetConnectAttr` waits until it is done.
- Until the function is done, all other functions of the connection and its statements return `HY010`, and `SQLEndTran` for the environment returns `HY115`.
- `SQLCancelHandle` can't interrupt an attempt to connect. When it succeeds, the driver closes the connection again and returns `HY008`. Limit the time with `SQL_ATTR_LOGIN_TIMEOUT`. A commit or rollback that has begun is always completed.
- `SQL_ATTR_CONNECTION_TIMEOUT` applies only to statements.
- A thread that impersonates another user waits until it is connected, because the driver's thread would connect as the user of the program.

On Windows 8 and later, programs don't have to ask again and again: they set an event with `SQL_ATTR_ASYNC_STMT_EVENT` or `SQL_ATTR_ASYNC_DBC_EVENT`, wait for it, and get the result with `SQLCompleteAsync`.

### Connection pools

On Windows the driver manager can keep connections open and give them to the next user. It only does so if `CPTimeout`, the number of seconds an unused connection is kept, is set for the driver. The installer only sets it if you ask for it, for example 60 seconds:

    msiexec /i firebird-odbc-driver-<version>-win-x64.msi CPTIMEOUT=60

An update keeps the value. To change it later, use the tab "Connection Pooling" of the ODBC Data Source Administrator, or add the text value `CPTimeout` to the key of the driver in `HKEY_LOCAL_MACHINE\SOFTWARE\ODBC\ODBCINST.INI`. The program has to ask for pooling, too, many frameworks do this.

Before a connection goes back into the pool, the driver rolls back what isn't committed, closes cursors, and sets the options of the connection to their defaults. With Firebird 4 and later it also resets the session on the server with `ALTER SESSION RESET`: the role, context variables, rows in global temporary tables, and settings such as the time zone. Triggers `ON DISCONNECT` and `ON CONNECT` are executed then, as for a new connection.

**Firebird 3 can't reset the session.** The next user of a pooled connection gets the role, the context variables and the temporary rows of the last one. Don't use a pool with Firebird 3 if your programs change these.

The driver doesn't support *driver-aware pooling* (`SQL_CP_DRIVER_AWARE`), with which a driver chooses the connection. It is for reusing a connection with another database or user. Firebird connections can't change these, so there is nothing to choose.

## Build from sources

### Prerequisites

Install [PowerShell](https://github.com/PowerShell/PowerShell) (v7+), then run:

```powershell
./install-prerequisites.ps1
```

This installs the required PowerShell modules ([InvokeBuild](https://github.com/nightroman/Invoke-Build) and [PSFirebird](https://github.com/fdcastel/PSFirebird)).

On Linux, you also need the unixODBC development package:

```bash
sudo apt-get install unixodbc unixodbc-dev
```

On macOS, install it with Homebrew:

```bash
brew install unixodbc
```

### Building

```powershell
Invoke-Build build -Configuration Release
```

This runs CMake to configure and build the driver. The output is:
- **Windows**: `build/Release/FirebirdODBC.dll`
- **Linux**: `build/libOdbcFb.so`
- **macOS**: `build/libOdbcFb.dylib`

### Testing

```powershell
Invoke-Build test -Configuration Release
```

This will build the driver, download Firebird 5.0, create test databases, register the ODBC driver, and run the full test suite with multiple charset configurations.

### Benchmark

`odbc_benchmark` is built with the tests and measures reading and writing. It uses the connection string in `FIREBIRD_ODBC_CONNECTION` and checks every result.

```
build/tests/odbc_benchmark                       # everything
build/tests/odbc_benchmark --rows 100000 insert  # only the ones with "insert" in their name
```

Use a release build, compare on the same machine, and note whether the database is local or on a server.

### Available tasks

| Task | Description |
|------|-------------|
| `build` | Build the driver and tests (default) |
| `test` | Build, install driver, create test databases, run tests |
| `install` | Register the ODBC driver on the system |
| `uninstall` | Unregister the ODBC driver |
| `clean` | Remove the build directory |

### Alternative: Visual Studio

After running `cmake -B build`, you can open `build/firebird-odbc-driver.sln` with Visual Studio 2022 or later.

## Development & Feedback

- https://github.com/FirebirdSQL/firebird-odbc-driver

