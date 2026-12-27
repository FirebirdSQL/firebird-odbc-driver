"""The driver as Python programs use it, through pyodbc.

pyodbc calls the ODBC functions in another order and with other options than the C++ tests:
SQLDescribeParam for NULL, long values in pieces, arrays of parameters, all text as UTF-16.

    pip install pyodbc
    FIREBIRD_ODBC_CONNECTION="Driver={Firebird ODBC Driver};Database=...;CHARSET=UTF8" python tests/python/test_pyodbc.py
"""
import datetime
import decimal
import os
import threading
import unittest

import pyodbc

CONNECTION = os.environ["FIREBIRD_ODBC_CONNECTION"]
D = decimal.Decimal
TEXT = "Grüße, 日本 😀 'quoted'"


class Base(unittest.TestCase):
    def setUp(self):
        self.connection = pyodbc.connect(CONNECTION)
        self.addCleanup(self.connection.close)
        self.cursor = self.connection.cursor()
        self.tables = set()

    def table(self, columns, name="PYODBC_TEST"):
        self.drop(name, missing_ok=True)
        self.cursor.execute(f"CREATE TABLE {name} ({columns})")
        self.connection.commit()
        if name not in self.tables:
            self.tables.add(name)
            self.addCleanup(self.drop, name)

    def drop(self, name, kind="TABLE", missing_ok=False):
        self.cursor.close()     # a statement that is still open keeps the table in use
        self.connection.rollback()
        self.cursor = self.connection.cursor()
        try:
            self.cursor.execute(f"DROP {kind} {name}")
            self.connection.commit()
        except pyodbc.Error:
            self.connection.rollback()
            if not missing_ok:
                raise

    def value(self, sql, *parameters):
        return self.cursor.execute(sql, *parameters).fetchval()


class Values(Base):
    def round_trip(self, column, *values):
        self.table(f"ID INTEGER, V {column}")
        for i, value in enumerate(values + (None,)):
            with self.subTest(column=column, value=repr(value)[:40]):
                self.cursor.execute("INSERT INTO PYODBC_TEST VALUES (?, ?)", i, value)
                result = self.value("SELECT V FROM PYODBC_TEST WHERE ID = ?", i)
                if isinstance(value, str) and len(value) > 100:
                    self.assertTrue(result == value, "the long text is different")
                else:
                    self.assertEqual(result, value)
                if value is not None:
                    self.assertIs(type(result), type(value))

    def test_numbers(self):
        self.round_trip("SMALLINT", 0, -32768, 32767)
        self.round_trip("INTEGER", -2**31, 2**31 - 1)
        self.round_trip("BIGINT", -2**63, 2**63 - 1)
        self.round_trip("NUMERIC(18,4)", D("0.0000"), D("-12345678901234.5678"), D("0.0001"))
        self.round_trip("DECIMAL(9,2)", D("-0.01"), D("1234567.89"))
        self.round_trip("DOUBLE PRECISION", 0.1, -1.5e300, 2.0**-1000)
        self.round_trip("BOOLEAN", True, False)

    def test_dates(self):
        self.round_trip("DATE", datetime.date(2024, 2, 29), datetime.date(1, 1, 1), datetime.date(9999, 12, 31))
        self.round_trip("TIME", datetime.time(0, 0, 0), datetime.time(23, 59, 59))
        self.round_trip("TIMESTAMP", datetime.datetime(2024, 2, 29, 1, 2, 3, 123400), datetime.datetime(1900, 1, 1))

    def test_text(self):
        self.round_trip("VARCHAR(100)", "", "a", TEXT, " spaces ")
        self.round_trip("BLOB SUB_TYPE TEXT", "", "a", TEXT)
        self.table("V CHAR(5)")
        self.cursor.execute("INSERT INTO PYODBC_TEST VALUES (?)", "ü")
        self.assertEqual(self.value("SELECT V FROM PYODBC_TEST"), "ü    ")

    def test_binary(self):
        every_byte = bytes(range(256))
        self.round_trip("BLOB SUB_TYPE BINARY", b"", b"\0", every_byte, every_byte * 1000)
        self.round_trip("VARCHAR(300) CHARACTER SET OCTETS", b"", b"\0", every_byte)

    # pyodbc sends long text in pieces with an odd number of bytes, so they end within a character
    def test_long_text(self):
        for unit in ("a1", "ü2", "日3", "😀4"):
            text = "".join(unit[:-1] + str(i % 10) for i in range(4000))
            self.round_trip("VARCHAR(8000)", text[:5461], text[:8000])
            self.round_trip("BLOB SUB_TYPE TEXT", text, text * 20)

    def test_long_text_in_an_expression(self):
        text = "aü" * 4000
        self.assertTrue(self.value("SELECT CAST(? AS VARCHAR(8000)) FROM RDB$DATABASE", text) == text)

    # pyodbc sets the limit for the connection and for each statement
    def test_timeout(self):
        self.connection.timeout = 1
        self.assertEqual(self.connection.timeout, 1)
        with self.assertRaises(pyodbc.Error) as error:
            self.connection.execute("EXECUTE BLOCK AS DECLARE I BIGINT = 0; BEGIN WHILE (1 = 1) DO I = I + 1; END")
        self.assertIn(error.exception.args[0], ("HYT00", "HYT01"))
        self.connection.timeout = 0
        self.assertEqual(self.value("SELECT 1 FROM RDB$DATABASE"), 1)

    def test_literals(self):
        self.assertEqual(self.value("SELECT 'Grüße 日本' FROM RDB$DATABASE"), "Grüße 日本")
        self.cursor.execute('SELECT 1 AS "Größe" FROM RDB$DATABASE')
        self.assertEqual(self.cursor.description[0][0], "Größe")
        self.assertEqual(self.value("SELECT {fn UCASE('abc')} FROM RDB$DATABASE"), "ABC")


class Statements(Base):
    def test_description(self):
        self.table("ID INTEGER NOT NULL, S VARCHAR(50), N NUMERIC(9,2), T TIMESTAMP, B BLOB SUB_TYPE BINARY")
        self.cursor.execute("SELECT * FROM PYODBC_TEST")
        self.assertEqual([(d[0], d[1], d[6]) for d in self.cursor.description],
                         [("ID", int, False), ("S", str, True), ("N", D, True),
                          ("T", datetime.datetime, True), ("B", bytearray, True)])
        self.assertEqual(self.cursor.description[1][3], 50)
        self.assertEqual(self.cursor.description[2][4:6], (9, 2))

    def test_rowcount(self):
        self.table("ID INTEGER")
        self.assertEqual(self.cursor.execute("INSERT INTO PYODBC_TEST VALUES (1)").rowcount, 1)
        self.cursor.execute("INSERT INTO PYODBC_TEST VALUES (2)")
        self.assertEqual(self.cursor.execute("UPDATE PYODBC_TEST SET ID = ID + 1").rowcount, 2)
        self.assertEqual(self.cursor.execute("DELETE FROM PYODBC_TEST WHERE ID = 0").rowcount, 0)

    def rows(self, count):
        start = datetime.datetime(2020, 1, 1)
        return [(i, None if i % 7 == 0 else "ü" * (i % 40), D(i) / 4, start + datetime.timedelta(minutes=i),
                 i / 3, i % 2 == 0, bytes([i % 256]) * (i % 20)) for i in range(count)]

    def test_executemany(self):
        for fast in (False, True):
            with self.subTest(fast_executemany=fast):
                self.table("ID INTEGER, S VARCHAR(40), N NUMERIC(18,2), T TIMESTAMP, D DOUBLE PRECISION, B BOOLEAN, "
                           "O VARCHAR(20) CHARACTER SET OCTETS")
                rows = self.rows(1000)
                cursor = self.connection.cursor()
                cursor.fast_executemany = fast
                cursor.executemany("INSERT INTO PYODBC_TEST VALUES (?, ?, ?, ?, ?, ?, ?)", rows)
                cursor.execute("SELECT * FROM PYODBC_TEST ORDER BY ID")
                self.assertEqual([tuple(row) for row in cursor.fetchall()], rows)
                cursor.close()

    def test_executemany_with_an_error(self):
        for fast in (False, True):
            with self.subTest(fast_executemany=fast):
                self.table("ID INTEGER NOT NULL PRIMARY KEY")
                cursor = self.connection.cursor()
                cursor.fast_executemany = fast
                with self.assertRaises(pyodbc.IntegrityError):
                    cursor.executemany("INSERT INTO PYODBC_TEST VALUES (?)", [(1,), (2,), (1,)])
                cursor.close()
                self.connection.rollback()
                self.assertEqual(self.value("SELECT COUNT(*) FROM PYODBC_TEST"), 0)

    def test_procedures(self):
        self.cursor.execute("CREATE OR ALTER PROCEDURE PYODBC_TEST_P (A INTEGER) RETURNS (O INTEGER, V VARCHAR(10)) AS "
                            "BEGIN O = A * 2; V = 'ü' || A; SUSPEND; O = 0; SUSPEND; END")
        self.connection.commit()
        self.addCleanup(self.drop, "PYODBC_TEST_P", "PROCEDURE")
        for sql, rows in (("SELECT * FROM PYODBC_TEST_P(?)", 2), ("{CALL PYODBC_TEST_P(?)}", 2),
                          ("EXECUTE PROCEDURE PYODBC_TEST_P(?)", 1)):
            with self.subTest(sql=sql):
                result = [tuple(row) for row in self.cursor.execute(sql, 4).fetchall()]
                self.assertEqual(result, [(8, "ü4"), (0, "ü4")][:rows])

    def test_returning(self):
        self.table("ID INTEGER GENERATED BY DEFAULT AS IDENTITY, S VARCHAR(10)")
        self.assertEqual(self.value("INSERT INTO PYODBC_TEST (S) VALUES (?) RETURNING ID", "a"), 1)
        self.connection.commit()
        self.assertEqual(self.value("SELECT S FROM PYODBC_TEST"), "a")

    def test_two_cursors(self):
        first = self.connection.cursor().execute("SELECT RDB$RELATION_ID FROM RDB$RELATIONS")
        self.assertIsNotNone(first.fetchone())
        self.assertEqual(self.value("SELECT 1 FROM RDB$DATABASE"), 1)
        self.assertIsNotNone(first.fetchone())
        first.close()


class Errors(Base):
    def check(self, error, state, sql, *parameters):
        with self.subTest(sql=sql), self.assertRaises(error) as caught:
            self.cursor.execute(sql, *parameters).fetchall()
        self.assertEqual(caught.exception.args[0], state)
        self.connection.rollback()

    def test_classes_and_states(self):
        self.table("ID INTEGER NOT NULL PRIMARY KEY")
        self.cursor.execute("INSERT INTO PYODBC_TEST VALUES (1)")
        self.connection.commit()
        self.check(pyodbc.ProgrammingError, "42000", "SELCT 1")
        self.check(pyodbc.ProgrammingError, "42S02", "SELECT * FROM NO_SUCH_TABLE")
        self.check(pyodbc.IntegrityError, "23000", "INSERT INTO PYODBC_TEST VALUES (?)", 1)
        self.check(pyodbc.IntegrityError, "23000", "INSERT INTO PYODBC_TEST VALUES (NULL)")
        self.assertEqual(self.value("SELECT COUNT(*) FROM PYODBC_TEST"), 1)

    def test_timeout(self):
        self.connection.timeout = 1     # for new cursors
        cursor = self.connection.cursor()
        with self.assertRaises(pyodbc.OperationalError) as caught:
            cursor.execute("SELECT COUNT(*) FROM RDB$FIELDS A, RDB$FIELDS B, RDB$FIELDS C, RDB$FIELDS D, RDB$FIELDS E").fetchall()
        self.assertEqual(caught.exception.args[0], "HYT00")
        cursor.close()
        self.assertEqual(self.value("SELECT 1 FROM RDB$DATABASE"), 1)


class Catalog(Base):
    def test_tables_columns_and_keys(self):
        self.table("ID INTEGER NOT NULL PRIMARY KEY, S VARCHAR(50), B BLOB SUB_TYPE TEXT")
        self.table("ID INTEGER NOT NULL PRIMARY KEY, P INTEGER REFERENCES PYODBC_TEST (ID)", "PYODBC_TEST_2")
        self.assertEqual([(r.table_name, r.table_type) for r in self.cursor.tables(table="PYODBC_TEST")],
                         [("PYODBC_TEST", "TABLE")])
        columns = [(r.column_name, r.type_name, r.column_size) for r in self.cursor.columns(table="PYODBC_TEST")]
        self.assertEqual(columns[:2], [("ID", "INTEGER", 10), ("S", "VARCHAR", 50)])
        self.assertEqual(columns[2][:2], ("B", "BLOB SUB_TYPE TEXT"))
        self.assertEqual([r.column_name for r in self.cursor.primaryKeys("PYODBC_TEST")], ["ID"])
        self.assertEqual([r.column_name for r in self.cursor.statistics("PYODBC_TEST", unique=True) if r.column_name], ["ID"])
        self.assertEqual([r.column_name for r in self.cursor.rowIdColumns("PYODBC_TEST")], ["ID"])
        self.assertEqual([(r.pktable_name, r.fktable_name, r.fkcolumn_name)
                          for r in self.cursor.foreignKeys(table="PYODBC_TEST")],
                         [("PYODBC_TEST", "PYODBC_TEST_2", "P")])
        self.assertTrue(self.cursor.getTypeInfo().fetchall())


class Connections(Base):
    def test_commit_and_rollback(self):
        self.table("ID INTEGER")
        self.cursor.execute("INSERT INTO PYODBC_TEST VALUES (1)")
        self.connection.rollback()
        self.assertEqual(self.value("SELECT COUNT(*) FROM PYODBC_TEST"), 0)
        self.cursor.execute("INSERT INTO PYODBC_TEST VALUES (1)")
        self.connection.commit()
        self.connection.rollback()
        self.assertEqual(self.value("SELECT COUNT(*) FROM PYODBC_TEST"), 1)

    def test_autocommit(self):
        self.table("ID INTEGER")
        self.connection.autocommit = True
        self.cursor.execute("INSERT INTO PYODBC_TEST VALUES (1)")
        self.connection.autocommit = False
        self.connection.rollback()
        self.assertEqual(self.value("SELECT COUNT(*) FROM PYODBC_TEST"), 1)

    def test_many_connections(self):
        for _ in range(100):
            connection = pyodbc.connect(CONNECTION, autocommit=True)
            self.assertEqual(connection.execute("SELECT 1 FROM RDB$DATABASE").fetchval(), 1)
            connection.close()

    def test_threads(self):
        results = []

        def work():
            connection = pyodbc.connect(CONNECTION)
            results.append(sum(connection.execute("SELECT CAST(? AS INTEGER) FROM RDB$DATABASE", i).fetchval()
                               for i in range(100)))
            connection.close()

        threads = [threading.Thread(target=work) for _ in range(6)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        self.assertEqual(results, [4950] * 6)


if __name__ == "__main__":
    print("pyodbc", pyodbc.version, flush=True)
    unittest.main(verbosity=2)
