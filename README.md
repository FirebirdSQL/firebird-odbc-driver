# firebird-odbc-driver

Firebird ODBC driver for Firebird 3.0 and later.

[![Build and Test](https://github.com/FirebirdSQL/firebird-odbc-driver/actions/workflows/build-and-test.yml/badge.svg)](https://github.com/FirebirdSQL/firebird-odbc-driver/actions/workflows/build-and-test.yml)

## Downloads

Download the latest release from the [GitHub Releases](https://github.com/FirebirdSQL/firebird-odbc-driver/releases) page.

| Platform | Files |
|----------|-------|
| Windows x64 | `.msi` installer, `.zip` archive |
| Linux x64 | `.tar.gz` archive |
| macOS 12 and later, Apple silicon (arm64) and Intel (x64) | `.tar.gz` archive |

### Installing on macOS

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
| **CHARSET** | - | Character set for connection | `UTF8`, `WIN1252`, `ISO8859_1`, `NONE`, etc. | `UTF8` |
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
| **ENABLECOMPATBIND** | - | Enable compatible bindings | `Y` or `N` | `Y` |
| **SETCOMPATBIND** | - | Set compatibility binding mode | Firebird compat string | (none) |
| **ENABLEWIRECOMPRESSION** | - | Enable wire protocol compression | `Y` or `N` | `N` |

### Parameter Details

#### DBNAME / DATABASE
Specifies the database location. Supports multiple formats:

- **Local**: `C:\data\mydb.fdb` or `/var/lib/firebird/mydb.fdb`
- **Remote**: `servername:/path/to/db.fdb` or `servername:C:\path\to\db.fdb`
- **TCP/IP with IP**: `192.168.1.100:/path/to/db.fdb`
- **Custom port**: `servername/3051:/path/to/db.fdb`
- **Alias**: `myalias` (defined in Firebird's `databases.conf`)

#### CLIENT
Names the Firebird client library to load:

- **Absolute path** (recommended): `C:\Firebird\fbclient.dll` or `/opt/firebird/lib/libfbclient.so`
- **Library name**: searched for by the operating system
- **Relative path**: looked for in the folder of the application first. If it is not there, it is loaded as written, which can find it in the current directory.

The library runs inside the application, so do not accept connection strings or file DSNs from untrusted sources.

#### CHARSET
Sets the character encoding for the connection. Common values:
- `UTF8` - Unicode (default)
- `WIN1252` - Western European (Windows)
- `WIN1251` - Cyrillic
- `ISO8859_1` - Latin-1
- `NONE` - No character set translation. This was the default in older versions

Without `CHARSET`, programs that use the functions without `W` or `SQL_C_CHAR` get and send text as UTF-8. If yours expects something else, such as the code page of Windows, set `CHARSET` to that, or to `NONE` for the old behaviour. A database that is created with `CREATE_DB` only gets a default character set if `CHARSET` is given.

Things to check before you rely on `UTF8` in a program that used `NONE`:
- A program that stored UTF-8 with `NONE` in a column with another character set, such as `WIN1252`, stored it wrongly without noticing. It now reads `Ã©` instead of `é`. Repair such rows once, after a backup, and only the affected ones: `UPDATE t SET c = CAST(CAST(c AS VARCHAR(10) CHARACTER SET OCTETS) AS VARCHAR(10) CHARACTER SET UTF8)`, with the length of the column. Until then, use `CHARSET=NONE`.
- Columns with character set `NONE` are passed on as they are stored. Expressions that mix them with other text, such as `c || 'x'`, fail with `Malformed string` if they hold something other than UTF-8. Say what they hold: `CAST(c AS VARCHAR(10) CHARACTER SET WIN1252)`.
- The server sends at most 8191 characters per value in UTF8. Longer text from a `VARCHAR` with another character set gives an error, as does `CAST(... AS VARCHAR(8192))` without a character set. Use a `BLOB`, or a `CHARSET` with one byte per character.
- Text takes up to 4 bytes per character. Size `SQL_C_CHAR` buffers by `SQL_DESC_OCTET_LENGTH`, plus one, not by the number of characters.

`SQL_C_WCHAR` and the `...W` functions use UTF-16 on every platform and convert it to and from this character set. For columns and connections with `NONE`, that is the code page of the system on Windows, and elsewhere the character set of the locale, or UTF-8 if the program has set none. On Linux and macOS, and with `UTF8` also on Windows, text with characters that the character set doesn't have is refused with SQLSTATE `22018`.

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

### Cancelling and time limits

- `SQLCancel`, called from another thread, stops what its statement is doing on the server: an execution as well as a fetch. The interrupted call returns `HY008`. Other statements of the connection are not affected.
- `SQL_ATTR_QUERY_TIMEOUT` limits, in seconds, how long a single call such as `SQLExecute` or `SQLFetch` may take. A call that takes longer returns `HYT00`. Time that the application spends between two calls doesn't count. The default is 0, no limit.

The transaction stays usable in both cases. With autocommit off, commit or roll back what was done before.

### Connection pools

On Windows the driver manager can keep connections open and give them to the next user. It only does so if `CPTimeout`, the number of seconds an unused connection is kept, is set for the driver. The installer doesn't set it. Use the tab "Connection Pooling" of the ODBC Data Source Administrator, or add the text value `CPTimeout` to the key of the driver in `HKEY_LOCAL_MACHINE\SOFTWARE\ODBC\ODBCINST.INI`. The program has to ask for pooling, too, many frameworks do this.

Before a connection goes back into the pool, the driver rolls back what isn't committed, closes cursors, and sets the options of the connection to their defaults. With Firebird 4 and later it also resets the session on the server with `ALTER SESSION RESET`: the role, context variables, rows in global temporary tables, and settings such as the time zone. Triggers `ON DISCONNECT` and `ON CONNECT` are executed then, as for a new connection.

**Firebird 3 can't reset the session.** The next user of a pooled connection gets the role, the context variables and the temporary rows of the last one. Don't use a pool with Firebird 3 if your programs change these.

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

