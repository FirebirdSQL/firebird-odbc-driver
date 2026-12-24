// tests/benchmark.cpp - how fast the driver reads and writes rows
//
//   odbc_benchmark [--rows N] [--runs N] [--check] [filter]
//
// Uses the connection string in FIREBIRD_ODBC_CONNECTION and creates the tables
// ODBC_BENCH_READ and ODBC_BENCH_WRITE in that database. Every run checks the
// number of rows and the sum of their values, so a driver that is fast because it
// leaves something out fails instead of winning. --check does one short run of
// everything; CTest uses it. Build with CMAKE_BUILD_TYPE=Release for real figures.

#ifdef _WIN32
#include <windows.h>
#endif
#include <sql.h>
#include <sqlext.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

static SQLHENV env = SQL_NULL_HENV;
static SQLHDBC dbc = SQL_NULL_HDBC;

static void Check(SQLRETURN rc, SQLSMALLINT type, SQLHANDLE handle, const std::string& what) {
    if (SQL_SUCCEEDED(rc)) return;
    SQLCHAR state[6] = "", text[1024] = "";
    SQLGetDiagRec(type, handle, 1, state, nullptr, text, sizeof(text), nullptr);
    throw std::runtime_error(what + ": [" + (char*)state + "] " + (char*)text);
}

class Statement {
public:
    SQLHSTMT h = SQL_NULL_HSTMT;
    Statement() { ::Check(SQLAllocHandle(SQL_HANDLE_STMT, dbc, &h), SQL_HANDLE_DBC, dbc, "SQLAllocHandle"); }
    ~Statement() { SQLFreeHandle(SQL_HANDLE_STMT, h); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    void Check(SQLRETURN rc, const char* what) { ::Check(rc, SQL_HANDLE_STMT, h, what); }
    void Exec(const std::string& sql) { Check(SQLExecDirect(h, (SQLCHAR*)sql.c_str(), SQL_NTS), sql.c_str()); }
    void Prepare(const char* sql) { Check(SQLPrepare(h, (SQLCHAR*)sql, SQL_NTS), sql); }
    void Set(SQLINTEGER attribute, SQLULEN value) {
        Check(SQLSetStmtAttr(h, attribute, (SQLPOINTER)value, 0), "SQLSetStmtAttr");
    }
};

static void AutoCommit(bool on) {
    Check(SQLSetConnectAttr(dbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)(SQLULEN)(on ? SQL_AUTOCOMMIT_ON : SQL_AUTOCOMMIT_OFF), 0),
          SQL_HANDLE_DBC, dbc, "SQL_ATTR_AUTOCOMMIT");
}

static void Commit() { Check(SQLEndTran(SQL_HANDLE_DBC, dbc, SQL_COMMIT), SQL_HANDLE_DBC, dbc, "commit"); }

static void Expect(const char* what, long long found, long long expected) {
    if (found != expected)
        throw std::runtime_error(std::string("wrong ") + what + ": " + std::to_string(found) + " instead of " +
                                 std::to_string(expected));
}

static long long SumBelow(long long n) { return n * (n - 1) / 2; }

// ----- reading: ODBC_BENCH_READ has the rows 0 .. rows-1 -----

static const char* const TEXT_PREFIX = "text of row ";

static void FillReadTable(int rows) {
    // DROP fails when the table is not there yet
    { Statement s; SQLExecDirect(s.h, (SQLCHAR*)"DROP TABLE ODBC_BENCH_READ", SQL_NTS); }
    Statement().Exec("CREATE TABLE ODBC_BENCH_READ (ID INTEGER, A INTEGER, B INTEGER, C BIGINT, D DOUBLE PRECISION, "
                     "E TIMESTAMP, T VARCHAR(60))");
    Statement().Exec("EXECUTE BLOCK AS DECLARE I INTEGER = 0; BEGIN WHILE (I < " + std::to_string(rows) + ") DO BEGIN "
                     "INSERT INTO ODBC_BENCH_READ VALUES (:I, :I, -:I, :I, :I / 2.0, TIMESTAMP '2020-01-01 12:00:00', '" +
                     TEXT_PREFIX + "' || :I); I = I + 1; END END");
}

static void ReadIntegers(int rows, SQLULEN rowset) {
    std::vector<SQLINTEGER> values[3];
    Statement s;
    s.Set(SQL_ATTR_ROW_ARRAY_SIZE, rowset);
    SQLULEN fetched = 0;
    s.Check(SQLSetStmtAttr(s.h, SQL_ATTR_ROWS_FETCHED_PTR, &fetched, 0), "SQL_ATTR_ROWS_FETCHED_PTR");
    for (int c = 0; c < 3; ++c) {
        values[c].resize(rowset);
        s.Check(SQLBindCol(s.h, (SQLUSMALLINT)(c + 1), SQL_C_SLONG, values[c].data(), 0, nullptr), "SQLBindCol");
    }
    s.Exec("SELECT ID, A, B FROM ODBC_BENCH_READ");
    long long count = 0, sum = 0, sumA = 0, sumB = 0;
    SQLRETURN rc;
    while (SQL_SUCCEEDED(rc = SQLFetch(s.h))) {
        count += fetched;
        for (SQLULEN i = 0; i < fetched; ++i) {
            sum += values[0][i];
            sumA += values[1][i];
            sumB += values[2][i];
        }
    }
    if (rc != SQL_NO_DATA) s.Check(rc, "SQLFetch");
    Expect("number of rows", count, rows);
    Expect("sum", sum, SumBelow(rows));
    Expect("sum", sumA, SumBelow(rows));
    Expect("sum", sumB, -SumBelow(rows));
}

static void ReadText(int rows) {
    char text[64];
    SQLLEN length = 0;
    Statement s;
    s.Check(SQLBindCol(s.h, 1, SQL_C_CHAR, text, sizeof(text), &length), "SQLBindCol");
    s.Exec("SELECT T FROM ODBC_BENCH_READ");
    const size_t prefix = strlen(TEXT_PREFIX);
    long long count = 0, sum = 0;
    SQLRETURN rc;
    while (SQL_SUCCEEDED(rc = SQLFetch(s.h))) {
        ++count;
        long long number = 0;
        for (size_t i = prefix; i < (size_t)length; ++i) number = number * 10 + text[i] - '0';
        sum += number;
    }
    if (rc != SQL_NO_DATA) s.Check(rc, "SQLFetch");
    Expect("number of rows", count, rows);
    Expect("sum", sum, SumBelow(rows));
}

static void ReadMixed(int rows, bool getData) {
    SQLINTEGER id = 0;
    SQLBIGINT c = 0;
    SQLDOUBLE d = 0;
    SQL_TIMESTAMP_STRUCT e{};
    char t[64];
    struct { SQLSMALLINT type; void* data; SQLLEN size, ind; } columns[] = {
        {SQL_C_SLONG, &id, 0, 0}, {SQL_C_SBIGINT, &c, 0, 0}, {SQL_C_DOUBLE, &d, 0, 0},
        {SQL_C_TYPE_TIMESTAMP, &e, 0, 0}, {SQL_C_CHAR, t, sizeof(t), 0}};
    Statement s;
    if (!getData)
        for (int i = 0; i < 5; ++i)
            s.Check(SQLBindCol(s.h, (SQLUSMALLINT)(i + 1), columns[i].type, columns[i].data, columns[i].size, &columns[i].ind),
                    "SQLBindCol");
    s.Exec("SELECT ID, C, D, E, T FROM ODBC_BENCH_READ");
    long long count = 0, sum = 0, years = 0;
    double sumD = 0;
    SQLRETURN rc;
    while (SQL_SUCCEEDED(rc = SQLFetch(s.h))) {
        if (getData)
            for (int i = 0; i < 5; ++i)
                s.Check(SQLGetData(s.h, (SQLUSMALLINT)(i + 1), columns[i].type, columns[i].data, columns[i].size, &columns[i].ind),
                        "SQLGetData");
        ++count;
        sum += id + c;
        sumD += d;
        years += e.year;
    }
    if (rc != SQL_NO_DATA) s.Check(rc, "SQLFetch");
    Expect("number of rows", count, rows);
    Expect("sum", sum, 2 * SumBelow(rows));
    Expect("sum", (long long)(sumD * 2 + 0.5), SumBelow(rows));
    Expect("sum of years", years, 2020LL * rows);
}

// ----- writing -----

static void EmptyWriteTable() {
    { Statement s; SQLExecDirect(s.h, (SQLCHAR*)"DROP TABLE ODBC_BENCH_WRITE", SQL_NTS); }
    Statement().Exec("CREATE TABLE ODBC_BENCH_WRITE (ID INTEGER, N BIGINT, T VARCHAR(60))");
}

static void CheckWriteTable(int rows) {
    Statement s;
    s.Exec("SELECT CAST(COUNT(*) AS INTEGER), CAST(SUM(ID) AS DOUBLE PRECISION), CAST(SUM(N) AS DOUBLE PRECISION), "
           "CAST(SUM(IIF(T = '" + std::string(TEXT_PREFIX) + "' || ID, 1, 0)) AS INTEGER) FROM ODBC_BENCH_WRITE");
    s.Check(SQLFetch(s.h), "SQLFetch");
    SQLINTEGER count = 0, texts = 0;
    SQLDOUBLE sum = 0, sumN = 0;
    SQLGetData(s.h, 1, SQL_C_SLONG, &count, 0, nullptr);
    SQLGetData(s.h, 2, SQL_C_DOUBLE, &sum, 0, nullptr);
    SQLGetData(s.h, 3, SQL_C_DOUBLE, &sumN, 0, nullptr);
    SQLGetData(s.h, 4, SQL_C_SLONG, &texts, 0, nullptr);
    Expect("number of rows", count, rows);
    Expect("sum", (long long)sum, SumBelow(rows));
    Expect("sum", (long long)sumN, 3 * SumBelow(rows));
    Expect("number of right texts", texts, rows);
}

static void Write(int rows, int perCall) {
    const size_t width = 60;
    std::vector<SQLINTEGER> id(perCall);
    std::vector<SQLBIGINT> n(perCall);
    std::vector<char> text(perCall * width);
    std::vector<SQLLEN> length(perCall);
    Statement s;
    s.Prepare("INSERT INTO ODBC_BENCH_WRITE (ID, N, T) VALUES (?, ?, ?)");
    s.Check(SQLBindParameter(s.h, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, id.data(), 0, nullptr), "SQLBindParameter");
    s.Check(SQLBindParameter(s.h, 2, SQL_PARAM_INPUT, SQL_C_SBIGINT, SQL_BIGINT, 0, 0, n.data(), 0, nullptr), "SQLBindParameter");
    s.Check(SQLBindParameter(s.h, 3, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, width, 0, text.data(), width, length.data()), "SQLBindParameter");
    for (int done = 0; done < rows;) {
        const int now = (std::min)(perCall, rows - done);
        for (int i = 0; i < now; ++i, ++done) {
            id[i] = done;
            n[i] = done * 3LL;
            length[i] = snprintf(&text[i * width], width, "%s%d", TEXT_PREFIX, done);
        }
        s.Set(SQL_ATTR_PARAMSET_SIZE, now);
        s.Check(SQLExecute(s.h), "SQLExecute");
    }
}

static void PrepareAndExecute(int statements) {
    for (int i = 0; i < statements; ++i) {
        Statement s;
        SQLINTEGER value = 0;
        s.Prepare("SELECT CAST(? AS INTEGER) FROM RDB$DATABASE");
        s.Check(SQLBindParameter(s.h, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &i, 0, nullptr), "SQLBindParameter");
        s.Check(SQLExecute(s.h), "SQLExecute");
        s.Check(SQLFetch(s.h), "SQLFetch");
        SQLGetData(s.h, 1, SQL_C_SLONG, &value, 0, nullptr);
        Expect("value", value, i);
    }
}

// ----- main -----

static int Run(int argc, char** argv) {
    int rows = 20000, runs = 11;
    bool check = false;
    std::string filter;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--check") check = true;
        else if ((arg == "--rows" || arg == "--runs") && i + 1 < argc && atoi(argv[i + 1]) > 0)
            (arg == "--rows" ? rows : runs) = atoi(argv[++i]);
        else if (arg.compare(0, 1, "-") == 0) {
            printf("usage: odbc_benchmark [--rows N] [--runs N] [--check] [filter]\n");
            return 2;
        }
        else filter = arg;
    }
    if (check) rows = 250, runs = 1;

    const char* connection = getenv("FIREBIRD_ODBC_CONNECTION");
    if (!connection || !*connection) {
        printf("FIREBIRD_ODBC_CONNECTION is not set\n");
        return 77;      // skipped, for CTest
    }
    SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env);
    SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);
    SQLAllocHandle(SQL_HANDLE_DBC, env, &dbc);
    Check(SQLDriverConnect(dbc, nullptr, (SQLCHAR*)connection, SQL_NTS, nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT),
          SQL_HANDLE_DBC, dbc, "connect");
    char version[64] = "";
    SQLGetInfo(dbc, SQL_DBMS_VER, version, sizeof(version), nullptr);
    printf("Firebird %s, %d rows, median of up to %d runs\n\n%-44s %12s %12s\n", version, rows, runs, "", "us per row", "fastest");

    FillReadTable(rows);

    struct Benchmark {
        std::string name;
        int count;
        std::function<void()> run;
        bool writes, autoCommit;
    };
    const int single = (std::max)(1, rows / 10);     // these are slower
    std::vector<Benchmark> all = {
        {"read 3 integers", rows, [&] { ReadIntegers(rows, 1); }, false, true},
        {"read 3 integers, rowset of 100", rows, [&] { ReadIntegers(rows, 100); }, false, true},
        {"read text", rows, [&] { ReadText(rows); }, false, true},
        {"read 5 columns of different types", rows, [&] { ReadMixed(rows, false); }, false, true},
        {"read 5 columns with SQLGetData", rows, [&] { ReadMixed(rows, true); }, false, true},
        {"insert, one transaction", single, [&] { Write(single, 1); }, true, false},
        {"insert, autocommit", single, [&] { Write(single, 1); }, true, true},
        {"insert, arrays of 100, one transaction", rows, [&] { Write(rows, 100); }, true, false},
        {"insert, arrays of 100, autocommit", single, [&] { Write(single, 100); }, true, true},
        {"prepare, execute and fetch one row", single, [&] { PrepareAndExecute(single); }, false, true},
    };

    int done = 0;
    for (const Benchmark& b : all) {
        if (b.name.find(filter) == std::string::npos) continue;
        std::vector<double> times;
        double total = 0;
        // Slow ones, for example single inserts over a network, stop after 5 seconds
        for (int i = 0; i < runs && (i < 3 || total < 5e6); ++i) {
            if (b.writes) EmptyWriteTable();
            AutoCommit(b.autoCommit);
            const auto start = std::chrono::steady_clock::now();
            try {
                b.run();
                Commit();
            } catch (const std::exception& e) {
                throw std::runtime_error("\"" + b.name + "\": " + e.what());
            }
            const double time = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
            total += time;
            times.push_back(time / b.count);
            AutoCommit(true);
            if (b.writes) CheckWriteTable(b.count);
        }
        std::sort(times.begin(), times.end());
        printf("%-44s %12.2f %12.2f\n", b.name.c_str(), times[times.size() / 2], times.front());
        fflush(stdout);
        ++done;
    }
    if (!done) {
        printf("no benchmark has \"%s\" in its name\n", filter.c_str());
        return 2;
    }
    for (const char* sql : {"DROP TABLE ODBC_BENCH_READ", "DROP TABLE ODBC_BENCH_WRITE"}) {
        Statement s;
        SQLExecDirect(s.h, (SQLCHAR*)sql, SQL_NTS);
    }
    return 0;
}

int main(int argc, char** argv) {
    int result = 1;
    try {
        result = Run(argc, argv);
    } catch (const std::exception& e) {
        printf("FAILED: %s\n", e.what());
    }
    // Also disconnects after an error
    if (dbc != SQL_NULL_HDBC) {
        SQLDisconnect(dbc);
        SQLFreeHandle(SQL_HANDLE_DBC, dbc);
    }
    if (env != SQL_NULL_HENV) SQLFreeHandle(SQL_HANDLE_ENV, env);
    return result;
}
