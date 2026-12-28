// tests/test_batch_arrays.cpp - parameter arrays that go to the server as a batch
//
// With Firebird 4 and later the sets of an INSERT, UPDATE or DELETE are sent
// together. Everything an application sees has to be the same as if they were
// executed one after the other: the values, the order, the counts, the status of
// each set, and what an error leaves behind. So except for the first test, which
// checks that batches are used at all, these pass without batches too.

#include "test_helpers.h"
#include <cstring>

class BatchArrayTest : public OdbcConnectedTest {
protected:
    SQLULEN processed = 99;
    std::vector<SQLUSMALLINT> status;

    void SetUp() override {
        OdbcConnectedTest::SetUp();
        if (::testing::Test::IsSkipped()) return;
        DropAll();
        Ddl("CREATE TABLE ODBC_TEST_BATCH (ID INTEGER NOT NULL PRIMARY KEY, T VARCHAR(50), N BIGINT)");
    }

    void TearDown() override {
        if (hStmt != SQL_NULL_HSTMT) {
            SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
            hStmt = SQL_NULL_HSTMT;
            SQLEndTran(SQL_HANDLE_DBC, hDbc, SQL_ROLLBACK);
            AutoCommit(true);
            DropAll();
        }
        OdbcConnectedTest::TearDown();
    }

    void DropAll() {
        for (const char* sql : {"DROP TRIGGER ODBC_TEST_BATCH_COMMIT", "DROP TABLE ODBC_TEST_BATCH",
                                "DROP TABLE ODBC_TEST_BATCH2", "DROP EXCEPTION ODBC_TEST_BATCH_E"})
            ExecIgnoreError(sql);
    }

    void Ddl(const char* sql) {
        ExecDirect(sql);
        ReallocStmt();
    }

    void AutoCommit(bool on) {
        SQLSetConnectAttr(hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)(intptr_t)(on ? SQL_AUTOCOMMIT_ON : SQL_AUTOCOMMIT_OFF), 0);
    }

    void SetArray(size_t count) {
        status.assign(count, 99);
        processed = 99;
        SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER)count, 0);
        SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_STATUS_PTR, status.data(), 0);
        SQLSetStmtAttr(hStmt, SQL_ATTR_PARAMS_PROCESSED_PTR, &processed, 0);
    }

    void BindInt(int n, std::vector<SQLINTEGER>& values, std::vector<SQLLEN>* ind = nullptr) {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, (SQLUSMALLINT)n, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER,
                                                   0, 0, values.data(), 0, ind ? ind->data() : nullptr)));
    }

    // Column-wise texts, each in a buffer of `width` bytes
    struct Texts {
        std::vector<char> data;
        std::vector<SQLLEN> ind;
    };

    Texts MakeTexts(const std::vector<const char*>& values, size_t width) {
        Texts t;
        t.data.assign(values.size() * width, 0);
        for (size_t i = 0; i < values.size(); ++i) {
            if (values[i]) memcpy(&t.data[i * width], values[i], strlen(values[i]));
            t.ind.push_back(values[i] ? (SQLLEN)strlen(values[i]) : SQL_NULL_DATA);
        }
        return t;
    }

    void BindTexts(int n, Texts& t, size_t width, SQLULEN size = 50) {
        ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, (SQLUSMALLINT)n, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
                                                   size, 0, t.data.data(), (SQLLEN)width, t.ind.data())));
    }

    // All rows of a query as text: "1|a;2|null;"
    std::string ReadAll(const char* sql) {
        SQLHSTMT stmt = AllocExtraStmt();
        std::string all;
        if (!SQL_SUCCEEDED(SQLExecDirect(stmt, (SQLCHAR*)sql, SQL_NTS))) all = GetOdbcError(SQL_HANDLE_STMT, stmt);
        SQLSMALLINT columns = 0;
        SQLNumResultCols(stmt, &columns);
        while (SQL_SUCCEEDED(SQLFetch(stmt))) {
            for (SQLSMALLINT c = 1; c <= columns; ++c) {
                char text[200] = {};
                SQLLEN ind = 0;
                SQLGetData(stmt, (SQLUSMALLINT)c, SQL_C_CHAR, text, sizeof(text), &ind);
                all += (c > 1 ? "|" : "") + std::string(ind == SQL_NULL_DATA ? "null" : text);
            }
            all += ";";
        }
        SQLFreeHandle(SQL_HANDLE_STMT, stmt);
        return all;
    }

    std::string Rows() { return ReadAll("SELECT ID, T FROM ODBC_TEST_BATCH ORDER BY ID"); }

    std::string Status() {
        std::string all;
        for (SQLUSMALLINT s : status)
            all += s == SQL_PARAM_SUCCESS ? "s" : s == SQL_PARAM_ERROR ? "E" : s == SQL_PARAM_UNUSED ? "-"
                 : s == SQL_PARAM_SUCCESS_WITH_INFO ? "i" : "?";
        return all;
    }

    SQLLEN RowCount() {
        SQLLEN count = -99;
        SQLRowCount(hStmt, &count);
        return count;
    }

    SQLRETURN Exec(const char* sql) { return SQLExecDirect(hStmt, (SQLCHAR*)sql, SQL_NTS); }
    std::string Error() { return GetOdbcError(SQL_HANDLE_STMT, hStmt); }
    std::string State() { return GetSqlState(SQL_HANDLE_STMT, hStmt); }
};

// Set by set, autocommit mode gives each set a transaction of its own
TEST_F(BatchArrayTest, SetsAreSentTogether) {
    if (GetServerMajorVersion(hDbc) < 4) GTEST_SKIP() << "batches need Firebird 4";
    std::vector<SQLINTEGER> ids{1, 2, 3, 4, 5};
    SetArray(5);
    BindInt(1, ids);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID, N) VALUES (?, CURRENT_TRANSACTION)"), SQL_SUCCESS) << Error();
    EXPECT_EQ(ReadAll("SELECT COUNT(*), COUNT(DISTINCT N) FROM ODBC_TEST_BATCH"), "5|1;");
}

TEST_F(BatchArrayTest, TextsOfDifferentLengths) {
    std::vector<SQLINTEGER> ids{1, 2, 3, 4, 5, 6, 7};
    Texts texts = MakeTexts({nullptr, "", "a", "trailing  ", "a much longer text than the others", "\xC3\xA9\xE2\x82\xAC", "z"}, 60);
    SetArray(7);
    BindInt(1, ids);
    BindTexts(2, texts, 60);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"), SQL_SUCCESS) << Error();
    EXPECT_EQ(Status(), "sssssss");
    EXPECT_EQ(processed, 7u);
    EXPECT_EQ(RowCount(), 7);
    // The bytes of the sixth text are two characters in UTF8 and five in most other character sets.
    // Without one for the connection, that of the column counts
    std::string charset = ReadAll("SELECT TRIM(C.RDB$CHARACTER_SET_NAME) FROM MON$ATTACHMENTS A JOIN RDB$CHARACTER_SETS C "
                                  "ON C.RDB$CHARACTER_SET_ID = A.MON$CHARACTER_SET_ID WHERE A.MON$ATTACHMENT_ID = CURRENT_CONNECTION");
    ASSERT_GT(charset.size(), 1u);
    charset.pop_back();
    const std::string length = ReadAll(("SELECT CHAR_LENGTH(CAST(CAST(x'C3A9E282AC' AS VARCHAR(5) CHARACTER SET " + charset +
                                        ") AS TYPE OF COLUMN ODBC_TEST_BATCH.T)) FROM RDB$DATABASE").c_str());
    ASSERT_GT(length.size(), 1u);
    EXPECT_EQ(ReadAll("SELECT ID, CHAR_LENGTH(T), T FROM ODBC_TEST_BATCH ORDER BY ID"),
              "1|null|null;2|0|;3|1|a;4|10|trailing  ;5|34|a much longer text than the others;"
              "6|" + length.substr(0, length.size() - 1) + "|\xC3\xA9\xE2\x82\xAC;7|1|z;");
}

// Every common type, NULL in a different set of each column, compared with the
// same rows stored one by one
TEST_F(BatchArrayTest, AllTypesLikeSingleRows) {
    const char* columns = "(ID INTEGER, S SMALLINT, B BIGINT, F FLOAT, D DOUBLE PRECISION, N NUMERIC(18,4), L BOOLEAN, "
                          "DT DATE, TM TIME, TS TIMESTAMP, C CHAR(10), V VARCHAR(30), O VARCHAR(8) CHARACTER SET OCTETS)";
    ReallocStmt();
    ExecIgnoreError("DROP TABLE ODBC_TEST_BATCH");
    Ddl((std::string("CREATE TABLE ODBC_TEST_BATCH ") + columns).c_str());
    Ddl((std::string("CREATE TABLE ODBC_TEST_BATCH2 ") + columns).c_str());

    struct Row {
        SQLINTEGER id;
        SQLSMALLINT s;
        SQLBIGINT b;
        SQLREAL f;
        SQLDOUBLE d;
        char n[24];
        unsigned char l;
        SQL_DATE_STRUCT dt;
        SQL_TIME_STRUCT tm;
        SQL_TIMESTAMP_STRUCT ts;
        char c[12];
        SQLWCHAR v[32];
        unsigned char o[8];
        SQLLEN ind[13];
    };
    const int N = 40;
    std::vector<Row> rows(N);
    for (int i = 0; i < N; ++i) {
        Row& r = rows[i];
        memset(&r, 0, sizeof(r));
        r.id = i;
        r.s = (SQLSMALLINT)(i * 1000 - 20000);
        r.b = ((SQLBIGINT)1 << (i + 20)) * (i % 2 ? -1 : 1);
        r.f = i / 4.0f;
        r.d = i / 3.0;
        snprintf(r.n, sizeof(r.n), "%d.%04d", i * 12345, i);
        r.l = i % 2;
        r.dt = {(SQLSMALLINT)(1990 + i), (SQLUSMALLINT)(i % 12 + 1), (SQLUSMALLINT)(i % 28 + 1)};
        r.tm = {(SQLUSMALLINT)(i % 24), (SQLUSMALLINT)i, (SQLUSMALLINT)(59 - i)};
        r.ts = {(SQLSMALLINT)(2000 + i), 2, 28, 23, (SQLUSMALLINT)i, 1, (SQLUINTEGER)i * 1000000};
        snprintf(r.c, sizeof(r.c), "c%d", i * i * i);
        std::string v = "text " + std::string(i % 20, 'x');
        for (size_t k = 0; k < v.size(); ++k) r.v[k] = (SQLWCHAR)v[k];
        for (int k = 0; k < 8; ++k) r.o[k] = (unsigned char)(i * 31 + k);
        r.ind[5] = r.ind[10] = r.ind[11] = SQL_NTS;
        r.ind[12] = i % 8 + 1;
        if (i % 14) r.ind[i % 14 - 1 ? i % 14 - 1 : 1] = SQL_NULL_DATA;
    }

    auto store = [&](const char* table, SQLULEN count, SQLLEN* offset) {
        ReallocStmt();
        SetArray(count);
        SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_BIND_TYPE, (SQLPOINTER)sizeof(Row), 0);
        SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_BIND_OFFSET_PTR, offset, 0);
        Row& r = rows[0];
        struct { SQLSMALLINT c, sql; SQLULEN size; SQLSMALLINT digits; void* p; SQLLEN length; } binds[] = {
            {SQL_C_SLONG, SQL_INTEGER, 0, 0, &r.id, 0},
            {SQL_C_SSHORT, SQL_SMALLINT, 0, 0, &r.s, 0},
            {SQL_C_SBIGINT, SQL_BIGINT, 0, 0, &r.b, 0},
            {SQL_C_FLOAT, SQL_REAL, 0, 0, &r.f, 0},
            {SQL_C_DOUBLE, SQL_DOUBLE, 0, 0, &r.d, 0},
            {SQL_C_CHAR, SQL_NUMERIC, 18, 4, r.n, sizeof(r.n)},
            {SQL_C_BIT, SQL_BIT, 0, 0, &r.l, 0},
            {SQL_C_TYPE_DATE, SQL_TYPE_DATE, 10, 0, &r.dt, 0},
            {SQL_C_TYPE_TIME, SQL_TYPE_TIME, 8, 0, &r.tm, 0},
            {SQL_C_TYPE_TIMESTAMP, SQL_TYPE_TIMESTAMP, 24, 4, &r.ts, 0},
            {SQL_C_CHAR, SQL_CHAR, 10, 0, r.c, sizeof(r.c)},
            {SQL_C_WCHAR, SQL_WVARCHAR, 30, 0, r.v, sizeof(r.v)},
            {SQL_C_BINARY, SQL_VARBINARY, 8, 0, r.o, sizeof(r.o)},
        };
        for (int k = 0; k < 13; ++k)
            ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, (SQLUSMALLINT)(k + 1), SQL_PARAM_INPUT, binds[k].c,
                                                       binds[k].sql, binds[k].size, binds[k].digits, binds[k].p,
                                                       binds[k].length, &r.ind[k])))
                << Error();
        std::string sql = std::string("INSERT INTO ") + table + " VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)";
        ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)sql.c_str(), SQL_NTS))) << Error();
        for (SQLULEN done = 0; done < (SQLULEN)N; done += count) {
            *offset = (SQLLEN)(done * sizeof(Row));
            ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << "row " << done << ": " << Error();
        }
    };
    SQLLEN offset = 0;
    store("ODBC_TEST_BATCH", N, &offset);
    store("ODBC_TEST_BATCH2", 1, &offset);
    ReallocStmt();

    EXPECT_EQ(ReadAll("SELECT COUNT(*), COUNT(S), COUNT(V) FROM ODBC_TEST_BATCH"),
              ReadAll("SELECT COUNT(*), COUNT(S), COUNT(V) FROM ODBC_TEST_BATCH2"));
    for (const char* c : {"S", "B", "F", "D", "N", "L", "DT", "TM", "TS", "C", "V", "O"}) {
        std::string sql = std::string("SELECT COUNT(*) FROM ODBC_TEST_BATCH A JOIN ODBC_TEST_BATCH2 B ON A.ID = B.ID WHERE A.") +
                          c + " IS NOT DISTINCT FROM B." + c;
        EXPECT_EQ(ReadAll(sql.c_str()), "40;") << c;
    }
}

// The failing set at each place, with and without autocommit
TEST_F(BatchArrayTest, ErrorAtEveryPlace) {
    for (bool automatic : {true, false}) {
        for (int bad = 0; bad < 5; ++bad) {
            SCOPED_TRACE((automatic ? "autocommit, set " : "manual commit, set ") + std::to_string(bad));
            ReallocStmt();
            ExecIgnoreError("DELETE FROM ODBC_TEST_BATCH");
            AutoCommit(automatic);

            std::vector<SQLINTEGER> ids{10, 20, 30, 40, 50};
            ids[bad] = 10;   // a duplicate of the first one ...
            std::vector<SQLLEN> ind(5, 0);
            if (!bad) ind[0] = SQL_NULL_DATA;   // ... or NULL
            SetArray(5);
            BindInt(1, ids, &ind);
            ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID) VALUES (?)"), SQL_ERROR);
            EXPECT_EQ(State(), "23000") << Error();
            EXPECT_EQ(Status(), std::string(bad, 's') + "E" + std::string(4 - bad, '-'));
            EXPECT_EQ(processed, (SQLULEN)bad + 1);

            if (automatic) Rollback();
            else Commit();
            AutoCommit(true);
            std::string expected;
            for (int i = 0; i < bad; ++i) expected += std::to_string(ids[i]) + ";";
            EXPECT_EQ(ReadAll("SELECT ID FROM ODBC_TEST_BATCH ORDER BY ID"), expected);

            // The statement works again
            ids = {1, 2, 3, 4, 5};
            ind.assign(5, 0);
            SetArray(5);
            EXPECT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID) VALUES (?)"), SQL_SUCCESS) << Error();
            EXPECT_EQ(Status(), "sssss");
            EXPECT_EQ(RowCount(), 5);
        }
    }
}

// The driver cuts such a text and warns about it; the set is stored
TEST_F(BatchArrayTest, TextTooLongForItsColumn) {
    std::vector<SQLINTEGER> ids{1, 2, 3};
    Texts texts = MakeTexts({"short", "123456789012345678901234567890123456789012345678901234567890", "last"}, 70);
    SetArray(3);
    BindInt(1, ids);
    BindTexts(2, texts, 70, 69);
    ASSERT_TRUE(SQL_SUCCEEDED(Exec("INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"))) << Error();
    EXPECT_EQ(State(), "01004") << Error();
    EXPECT_EQ(Status(), "sis");
    EXPECT_EQ(Rows(), "1|short;2|12345678901234567890123456789012345678901234567890;3|last;");
}

// The server refuses a text, in the middle of the array
TEST_F(BatchArrayTest, TextTheServerRefuses) {
    Ddl("ALTER TABLE ODBC_TEST_BATCH ADD CHECK (CHAR_LENGTH(T) < 6)");
    std::vector<SQLINTEGER> ids{1, 2, 3};
    Texts texts = MakeTexts({"short", "too long", "last"}, 20);
    SetArray(3);
    BindInt(1, ids);
    BindTexts(2, texts, 20);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"), SQL_ERROR);
    EXPECT_EQ(State(), "23000") << Error();
    EXPECT_EQ(Status(), "sE-");
    EXPECT_EQ(Rows(), "1|short;");
}

// A text that is no number is found by the server, set by set or in a batch
TEST_F(BatchArrayTest, TextThatIsNoNumber) {
    Texts texts = MakeTexts({"7", "8", "nine", "10"}, 10);
    SetArray(4);
    BindTexts(1, texts, 10, 9);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID) VALUES (CAST(? AS VARCHAR(9)))"), SQL_ERROR);
    EXPECT_NE(Error().find("nine"), std::string::npos) << Error();
    EXPECT_EQ(Status(), "ssE-");
    EXPECT_EQ(processed, 3u);
    EXPECT_EQ(Rows(), "7|null;8|null;");
}

TEST_F(BatchArrayTest, ErrorTextOfAnException) {
    Ddl("CREATE EXCEPTION ODBC_TEST_BATCH_E 'not allowed'");
    Ddl("CREATE TRIGGER ODBC_TEST_BATCH_BI FOR ODBC_TEST_BATCH BEFORE INSERT AS BEGIN "
        "IF (NEW.ID = 3) THEN EXCEPTION ODBC_TEST_BATCH_E 'three is not allowed'; END");
    std::vector<SQLINTEGER> ids{1, 2, 3, 4};
    SetArray(4);
    BindInt(1, ids);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID) VALUES (?)"), SQL_ERROR);
    EXPECT_NE(Error().find("three is not allowed"), std::string::npos) << Error();
    EXPECT_EQ(Status(), "ssE-");
    EXPECT_EQ(Rows(), "1|null;2|null;");
}

TEST_F(BatchArrayTest, CountsOfUpdatesAndDeletes) {
    Ddl("EXECUTE BLOCK AS DECLARE I INTEGER = 0; BEGIN WHILE (I < 20) DO BEGIN "
        "INSERT INTO ODBC_TEST_BATCH VALUES (:I, 'old', MOD(:I, 4)); I = I + 1; END END");
    std::vector<SQLINTEGER> groups{0, 77, 1};
    Texts texts = MakeTexts({"zero", "none", "one"}, 10);
    SetArray(3);
    BindTexts(1, texts, 10);
    BindInt(2, groups);
    ASSERT_TRUE(SQL_SUCCEEDED(Exec("UPDATE ODBC_TEST_BATCH SET T = ? WHERE N = ?"))) << Error();
    SQLLEN diag = -99;
    SQLGetDiagField(SQL_HANDLE_STMT, hStmt, 0, SQL_DIAG_ROW_COUNT, &diag, 0, nullptr);
    EXPECT_EQ(diag, 10);
    EXPECT_EQ(RowCount(), 10);
    EXPECT_EQ(Status(), "sss");
    EXPECT_EQ(ReadAll("SELECT T, COUNT(*) FROM ODBC_TEST_BATCH GROUP BY T ORDER BY T"), "old|10;one|5;zero|5;");

    ReallocStmt();
    groups = {2, 2, 3};   // the second one finds nothing any more
    SetArray(3);
    BindInt(1, groups);
    ASSERT_TRUE(SQL_SUCCEEDED(Exec("DELETE FROM ODBC_TEST_BATCH WHERE N = ?"))) << Error();
    EXPECT_EQ(RowCount(), 10);
    EXPECT_EQ(ReadAll("SELECT COUNT(*) FROM ODBC_TEST_BATCH"), "10;");
}

TEST_F(BatchArrayTest, NothingFound) {
    std::vector<SQLINTEGER> ids{1, 2};
    SetArray(2);
    BindInt(1, ids);
    ASSERT_NE(Exec("DELETE FROM ODBC_TEST_BATCH WHERE ID = ?"), SQL_ERROR) << Error();
    EXPECT_EQ(RowCount(), 0);
    EXPECT_EQ(processed, 2u);
}

TEST_F(BatchArrayTest, UpdateOrInsertAndMerge) {
    std::vector<SQLINTEGER> ids{1, 2, 1, 3};
    Texts texts = MakeTexts({"a", "b", "c", "d"}, 10);
    SetArray(4);
    BindInt(1, ids);
    BindTexts(2, texts, 10);
    ASSERT_EQ(Exec("UPDATE OR INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"), SQL_SUCCESS) << Error();
    EXPECT_EQ(RowCount(), 4);
    EXPECT_EQ(Rows(), "1|c;2|b;3|d;");

    ReallocStmt();
    ids = {3, 4, 4, 5};
    SetArray(4);
    BindInt(1, ids);
    ASSERT_EQ(Exec("MERGE INTO ODBC_TEST_BATCH B USING (SELECT CAST(? AS INTEGER) ID FROM RDB$DATABASE) S ON B.ID = S.ID "
                   "WHEN MATCHED THEN UPDATE SET T = 'matched' WHEN NOT MATCHED THEN INSERT (ID, T) VALUES (S.ID, 'new')"),
              SQL_SUCCESS)
        << Error();
    EXPECT_EQ(RowCount(), 4);
    EXPECT_EQ(Rows(), "1|c;2|b;3|matched;4|matched;5|new;");
}

// A set sees what the sets before it did
TEST_F(BatchArrayTest, LaterSetsSeeEarlierOnes) {
    std::vector<SQLINTEGER> steps{5, 10, 100};
    SetArray(3);
    BindInt(1, steps);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID) SELECT COALESCE(MAX(ID), 0) + CAST(? AS INTEGER) FROM ODBC_TEST_BATCH"),
              SQL_SUCCESS)
        << Error();
    EXPECT_EQ(Rows(), "5|null;15|null;115|null;");
}

TEST_F(BatchArrayTest, IgnoredSetsAndAnError) {
    std::vector<SQLINTEGER> ids{1, 1, 2, 3, 2, 4};
    std::vector<SQLUSMALLINT> operation{SQL_PARAM_PROCEED, SQL_PARAM_IGNORE, SQL_PARAM_PROCEED,
                                        SQL_PARAM_IGNORE, SQL_PARAM_PROCEED, SQL_PARAM_PROCEED};
    SetArray(6);
    SQLSetStmtAttr(hStmt, SQL_ATTR_PARAM_OPERATION_PTR, operation.data(), 0);
    BindInt(1, ids);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID) VALUES (?)"), SQL_ERROR);
    EXPECT_EQ(Status(), "s-s-E-");
    EXPECT_EQ(processed, 3u);
    EXPECT_EQ(Rows(), "1|null;2|null;");
}

// More than one batch holds, with a few long texts among short ones
TEST_F(BatchArrayTest, MoreThanOneBatch) {
    ReallocStmt();
    ExecIgnoreError("DROP TABLE ODBC_TEST_BATCH");
    Ddl("CREATE TABLE ODBC_TEST_BATCH (ID INTEGER NOT NULL, T VARCHAR(8000) CHARACTER SET NONE)");
    const int N = 3000;
    const size_t WIDTH = 8001;
    std::vector<SQLINTEGER> ids(N);
    std::vector<char> data(N * WIDTH, 'x');
    std::vector<SQLLEN> ind(N);
    long long total = 0;
    for (int i = 0; i < N; ++i) {
        ids[i] = i;
        ind[i] = i % 100 == 50 ? 8000 : i % 7;
        total += ind[i];
    }
    SetArray(N);
    BindInt(1, ids);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 8000, 0,
                                               data.data(), WIDTH, ind.data())));
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"), SQL_SUCCESS) << Error();
    EXPECT_EQ(processed, (SQLULEN)N);
    EXPECT_EQ(RowCount(), N);
    EXPECT_EQ(Status(), std::string(N, 's'));
    EXPECT_EQ(ReadAll("SELECT COUNT(*), COUNT(DISTINCT ID), SUM(CHAR_LENGTH(T)) FROM ODBC_TEST_BATCH"),
              std::to_string(N) + "|" + std::to_string(N) + "|" + std::to_string(total) + ";");

    // An error behind the first batch keeps all sets before it
    ReallocStmt();
    ExecDirect("DELETE FROM ODBC_TEST_BATCH");
    ReallocStmt();
    std::vector<SQLLEN> idInd(N, 0);
    idInd[2500] = SQL_NULL_DATA;
    SetArray(N);
    BindInt(1, ids, &idInd);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 8000, 0,
                                               data.data(), WIDTH, ind.data())));
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"), SQL_ERROR);
    EXPECT_EQ(processed, 2501u);
    EXPECT_EQ(Status(), std::string(2500, 's') + "E" + std::string(499, '-'));
    EXPECT_EQ(ReadAll("SELECT COUNT(*), MAX(ID) FROM ODBC_TEST_BATCH"), "2500|2499;");
}

// Texts at the length limit of Firebird
TEST_F(BatchArrayTest, LongestTexts) {
    ReallocStmt();
    ExecIgnoreError("DROP TABLE ODBC_TEST_BATCH");
    Ddl("CREATE TABLE ODBC_TEST_BATCH (ID INTEGER NOT NULL, T VARCHAR(32765) CHARACTER SET OCTETS)");
    const size_t WIDTH = 32766;
    std::vector<SQLINTEGER> ids{1, 2, 3, 4};
    std::vector<char> data(4 * WIDTH, 'y');
    std::vector<SQLLEN> ind{3, 32765, 0, 32764};
    SetArray(4);
    BindInt(1, ids);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_BINARY, SQL_VARBINARY, 32765, 0,
                                               data.data(), WIDTH, ind.data())));
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"), SQL_SUCCESS) << Error();
    EXPECT_EQ(ReadAll("SELECT ID, OCTET_LENGTH(T) FROM ODBC_TEST_BATCH ORDER BY ID"), "1|3;2|32765;3|0;4|32764;");
}

// Values supplied by SQLPutData in the middle of an array
TEST_F(BatchArrayTest, DataAtExecutionBetweenOtherSets) {
    std::vector<SQLINTEGER> ids{1, 2, 3, 4, 5};
    Texts texts = MakeTexts({"one", "two", "", "four", "five"}, 10);
    texts.ind[2] = SQL_DATA_AT_EXEC;
    SetArray(5);
    BindInt(1, ids);
    BindTexts(2, texts, 10);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"), SQL_NEED_DATA) << Error();
    SQLPOINTER token = nullptr;
    ASSERT_EQ(SQLParamData(hStmt, &token), SQL_NEED_DATA) << Error();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPutData(hStmt, (SQLPOINTER) "three", 5))) << Error();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLParamData(hStmt, &token))) << Error();
    EXPECT_EQ(Status(), "sssss");
    EXPECT_EQ(processed, 5u);
    EXPECT_EQ(RowCount(), 5);
    EXPECT_EQ(Rows(), "1|one;2|two;3|three;4|four;5|five;");
}

// The set before the one that waits for data fails: there is nothing to wait for
TEST_F(BatchArrayTest, ErrorBeforeDataAtExecution) {
    std::vector<SQLINTEGER> ids{1, 1, 3};
    Texts texts = MakeTexts({"one", "two", ""}, 10);
    texts.ind[2] = SQL_DATA_AT_EXEC;
    SetArray(3);
    BindInt(1, ids);
    BindTexts(2, texts, 10);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"), SQL_ERROR);
    EXPECT_EQ(State(), "23000") << Error();
    EXPECT_EQ(Status(), "sE-");
    EXPECT_EQ(processed, 2u);
    EXPECT_EQ(Rows(), "1|one;");
}

// Arrays with a BLOB go set by set
TEST_F(BatchArrayTest, Blobs) {
    ReallocStmt();
    ExecIgnoreError("DROP TABLE ODBC_TEST_BATCH");
    Ddl("CREATE TABLE ODBC_TEST_BATCH (ID INTEGER NOT NULL, T BLOB SUB_TYPE TEXT)");
    std::vector<SQLINTEGER> ids{1, 2, 3};
    Texts texts = MakeTexts({"first", nullptr, "third"}, 10);
    SetArray(3);
    BindInt(1, ids);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_LONGVARCHAR, 100, 0,
                                               texts.data.data(), 10, texts.ind.data())));
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)"), SQL_SUCCESS) << Error();
    EXPECT_EQ(Rows(), "1|first;2|null;3|third;");
}

// Prepared once, executed with arrays of different sizes and single sets
TEST_F(BatchArrayTest, SameStatementAgainAndAgain) {
    std::vector<SQLINTEGER> ids(50);
    std::vector<char> data(50 * 20);
    std::vector<SQLLEN> ind(50);
    BindInt(1, ids);
    ASSERT_TRUE(SQL_SUCCEEDED(SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 19, 0, data.data(), 20, ind.data())));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_BATCH (ID, T) VALUES (?, ?)", SQL_NTS)));
    int next = 0;
    for (int size : {50, 1, 2, 7, 1, 50, 3}) {
        for (int i = 0; i < size; ++i) {
            ids[i] = ++next;
            ind[i] = next % 5 ? snprintf(&data[i * 20], 20, "%d", next * next) : SQL_NULL_DATA;
        }
        SetArray(size);
        ASSERT_TRUE(SQL_SUCCEEDED(SQLExecute(hStmt))) << Error();
        EXPECT_EQ(RowCount(), size);
        EXPECT_EQ(processed, (SQLULEN)size);
    }
    EXPECT_EQ(ReadAll("SELECT COUNT(*), COUNT(T), SUM(CASE WHEN CAST(T AS INTEGER) = ID * ID THEN 1 END) FROM ODBC_TEST_BATCH"),
              "114|92|92;");
}

// An open cursor of another statement survives the commit of the array
TEST_F(BatchArrayTest, OpenCursorOfAnotherStatement) {
    SQLHSTMT reader = AllocExtraStmt();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLExecDirect(reader, (SQLCHAR*)"SELECT RDB$FIELD_NAME FROM RDB$FIELDS", SQL_NTS)));
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(reader)));
    std::vector<SQLINTEGER> ids{1, 2, 3};
    SetArray(3);
    BindInt(1, ids);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID) VALUES (?)"), SQL_SUCCESS) << Error();
    ASSERT_TRUE(SQL_SUCCEEDED(SQLFetch(reader))) << GetOdbcError(SQL_HANDLE_STMT, reader);
    SQLFreeHandle(SQL_HANDLE_STMT, reader);
    Rollback();
    EXPECT_EQ(Rows(), "1|null;2|null;3|null;");
}

TEST_F(BatchArrayTest, RollbackTakesTheWholeArrayBack) {
    AutoCommit(false);
    std::vector<SQLINTEGER> ids{1, 2, 3};
    SetArray(3);
    BindInt(1, ids);
    ASSERT_EQ(Exec("INSERT INTO ODBC_TEST_BATCH (ID) VALUES (?)"), SQL_SUCCESS) << Error();
    EXPECT_EQ(Rows(), "1|null;2|null;3|null;");
    Rollback();
    EXPECT_EQ(Rows(), "");
}

// The commit itself fails: nothing is stored, and no set is reported as stored
TEST_F(BatchArrayTest, FailingCommit) {
    if (GetServerMajorVersion(hDbc) < 4) GTEST_SKIP() << "set by set, only the first commit is tried";
    Ddl("CREATE EXCEPTION ODBC_TEST_BATCH_E 'no commit'");
    ExecDirect("CREATE TRIGGER ODBC_TEST_BATCH_COMMIT ON TRANSACTION COMMIT AS BEGIN "
               "IF (RDB$GET_CONTEXT('USER_SESSION', 'ODBC_TEST_FAIL') = '1') THEN EXCEPTION ODBC_TEST_BATCH_E; END");
    ReallocStmt();
    std::vector<SQLINTEGER> ids{1, 2, 3};
    SetArray(3);
    BindInt(1, ids);
    ASSERT_EQ(SQLPrepare(hStmt, (SQLCHAR*)"INSERT INTO ODBC_TEST_BATCH (ID, N) VALUES (?, RDB$SET_CONTEXT('USER_SESSION', 'ODBC_TEST_FAIL', '1'))", SQL_NTS), SQL_SUCCESS) << Error();
    EXPECT_EQ(SQLExecute(hStmt), SQL_ERROR);
    EXPECT_NE(Error().find("no commit"), std::string::npos) << Error();
    EXPECT_EQ(Status(), "EEE");
    EXPECT_NE(RowCount(), 3);

    AutoCommit(false);
    ExecIgnoreError("EXECUTE BLOCK AS DECLARE I INTEGER; BEGIN I = RDB$SET_CONTEXT('USER_SESSION', 'ODBC_TEST_FAIL', NULL); END");
    Commit();
    AutoCommit(true);
    EXPECT_EQ(Rows(), "");
}
