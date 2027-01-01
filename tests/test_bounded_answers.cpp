// tests/test_bounded_answers.cpp — array parameters and services

#include "test_helpers.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace {

void* LoadDriverFunction(const char* name) {
    const std::string path = FindDriverLibrary();
    if (path.empty())
        return nullptr;
#ifdef _WIN32
    HMODULE driver = LoadLibraryA(path.c_str());
    return driver ? (void*)GetProcAddress(driver, name) : nullptr;
#else
    void* driver = dlopen(path.c_str(), RTLD_NOW | RTLD_NODELETE);
    return driver ? dlsym(driver, name) : nullptr;
#endif
}

} // namespace

// ===== Array columns in the WHERE of an UPDATE =====

class ArrayParameterTest : public OdbcConnectedTest {
protected:
    // Runs the statement with these texts as parameters.
    SQLRETURN Run(const char* sql, std::vector<std::string> values) {
        ReallocStmt();
        SQLRETURN ret = SQLPrepare(hStmt, (SQLCHAR*)sql, SQL_NTS);
        std::vector<SQLLEN> lengths(values.size(), SQL_NTS);
        for (size_t i = 0; SQL_SUCCEEDED(ret) && i < values.size(); ++i)
            ret = SQLBindParameter(hStmt, (SQLUSMALLINT)(i + 1), SQL_PARAM_INPUT, SQL_C_CHAR,
                                   SQL_VARCHAR, 100, 0, values[i].data(),
                                   (SQLLEN)values[i].size() + 1, &lengths[i]);
        if (SQL_SUCCEEDED(ret))
            ret = SQLExecute(hStmt);
        return ret;
    }
};

TEST_F(ArrayParameterTest, UpdateComparesSeveralArrays) {
    TempTable table(this, "ARRAY_WHERE_TEST",
                    "ID INTEGER, NOTE VARCHAR(20), FIRST_ARR INTEGER[3], \"Second Arr\" INTEGER[3]");

    SQLRETURN ret = Run("INSERT INTO ARRAY_WHERE_TEST VALUES (?, 'a', ?, ?)",
                        { "1", "{1,2,3}", "{4,5,6}" });
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);

    // Two arrays to replace, and marks that are not parameters.
    const char* update =
        "UPDATE ARRAY_WHERE_TEST /* why? */ SET NOTE = 'b?', FIRST_ARR=?, \"Second Arr\" = ?\n"
        "WHERE ID = ? AND FIRST_ARR=? AND \"Second Arr\" = ? -- really?";

    ret = Run(update, { "{7,8,9}", "{10,11,12}", "1", "{1,2,3}", "{4,5,6}" });
    ASSERT_TRUE(SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    SQLLEN rows = -1;
    SQLRowCount(hStmt, &rows);
    EXPECT_EQ(rows, 1);

    // The old values no longer match.
    ret = Run(update, { "{7,8,9}", "{10,11,12}", "1", "{1,2,3}", "{4,5,6}" });
    ASSERT_TRUE(ret == SQL_NO_DATA || SQL_SUCCEEDED(ret)) << GetOdbcError(SQL_HANDLE_STMT, hStmt);
    rows = -1;
    SQLRowCount(hStmt, &rows);
    EXPECT_EQ(rows, 0);

    ReallocStmt();
    ExecDirect("SELECT NOTE, FIRST_ARR[1], \"Second Arr\"[3] FROM ARRAY_WHERE_TEST");
    ASSERT_EQ(SQLFetch(hStmt), SQL_SUCCESS);
    SQLCHAR note[21] = {};
    SQLINTEGER first = 0, last = 0;
    SQLGetData(hStmt, 1, SQL_C_CHAR, note, sizeof(note), nullptr);
    SQLGetData(hStmt, 2, SQL_C_SLONG, &first, 0, nullptr);
    SQLGetData(hStmt, 3, SQL_C_SLONG, &last, 0, nullptr);
    EXPECT_STREQ((char*)note, "b?");
    EXPECT_EQ(first, 7);
    EXPECT_EQ(last, 12);
    ReallocStmt();
}

#ifdef _WIN32

// ===== Services through the setup entry point =====

namespace {

// "KEY=value" pairs, each with its null, and one more at the end.
std::string Attributes(std::initializer_list<std::string> pairs) {
    std::string out;
    for (const std::string& pair : pairs)
        out += pair + '\0';
    return out + '\0';
}

std::string FileText(const std::string& path) {
    std::ifstream file(path);
    return std::string(std::istreambuf_iterator<char>(file), {});
}

} // namespace

TEST(SetupServiceTest, BackupAndRestoreWriteTheirLog) {
    using ConfigDsn = BOOL (WINAPI*)(HWND, WORD, LPCSTR, LPCSTR);
    auto configDsn = (ConfigDsn)LoadDriverFunction("ConfigDSN");
    std::string database = ConnectionValue("DATABASE");
    if (database.empty())
        database = ConnectionValue("DBNAME");
    if (!configDsn || database.empty())
        GTEST_SKIP() << "no driver library or no database";

    char folder[MAX_PATH] = {};
    ASSERT_GT(GetTempPathA(MAX_PATH, folder), 0u);
    const std::string base = folder + std::string("fbodbc_") + std::to_string(GetCurrentProcessId());
    const std::string backup = base + ".fbk", restored = base + ".fdb", log = base + ".log";
    const std::string user = "UID=" + ConnectionValue("UID"), password = "PWD=" + ConnectionValue("PWD");
    const std::string client = "Client=" + ConnectionValue("CLIENT");
    const WORD addDsn = 1; // ODBC_ADD_DSN

    const std::string backupArgs = Attributes({ "BACKUP_DB=" + database, "BACKUPFILE=" + backup,
                                                "LOGFILE=" + log, user, password, client });
    const BOOL saved = configDsn(nullptr, addDsn, "Firebird ODBC Driver", backupArgs.c_str());
    const std::string backupLog = FileText(log);
    EXPECT_TRUE(saved) << backupLog;
    EXPECT_NE(backupLog.find("gbak:"), std::string::npos) << backupLog;

    if (saved) {
        const std::string restoreArgs = Attributes({ "RESTORE_DB=" + restored, "BACKUPFILE=" + backup,
                                                     "LOGFILE=" + log, user, password, client });
        EXPECT_TRUE(configDsn(nullptr, addDsn, "Firebird ODBC Driver", restoreArgs.c_str()));
        const std::string restoreLog = FileText(log);
        EXPECT_NE(restoreLog.find("created database"), std::string::npos) << restoreLog;
        EXPECT_NE(GetFileAttributesA(restored.c_str()), INVALID_FILE_ATTRIBUTES);
    }

    for (const std::string& path : { backup, restored, log })
        DeleteFileA(path.c_str());
}

#endif // _WIN32
