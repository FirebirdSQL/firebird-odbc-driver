// The driver as .NET programs use it, through System.Data.Odbc.
//
// It uses the W functions and SQL_C_WCHAR, SQLDescribeCol and SQLColAttribute for each column,
// SQLGetData for each value, and connection attributes of its own for snapshots.
//
//     FIREBIRD_ODBC_CONNECTION="Driver={Firebird ODBC Driver};Database=...;CHARSET=UTF8" dotnet run --project tests/dotnet
//
// A name, or a part of it, as the argument runs only the tests that contain it.
using System.Data;
using System.Data.Odbc;
using System.Reflection;

var connectionString = Environment.GetEnvironmentVariable("FIREBIRD_ODBC_CONNECTION")
    ?? throw new Exception("FIREBIRD_ODBC_CONNECTION is not set");
int run = 0, failed = 0;
foreach (var test in typeof(Tests).GetMethods(BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly)
                                  .Where(m => m.ReturnType == typeof(void) && m.GetParameters().Length == 0 && !m.IsSpecialName && m.Name != "Dispose"))
{
    if (args.Length > 0 && !test.Name.Contains(args[0])) continue;
    ++run;
    try
    {
        using var tests = new Tests(connectionString);
        test.Invoke(tests, null);
        Console.WriteLine($"ok      {test.Name}");
    }
    catch (Exception e)
    {
        ++failed;
        Console.WriteLine($"FAILED  {test.Name}\n{(e as TargetInvocationException)?.InnerException ?? e}");
    }
}
Console.WriteLine($"{run} tests, {failed} failed");
return failed > 0 || run == 0 ? 1 : 0;

sealed class Tests : IDisposable
{
    const string Text = "Grüße, 日本 😀 'quoted'";
    readonly string connectionString;
    readonly OdbcConnection connection;
    readonly List<string> drops = new();

    public Tests(string connectionString)
    {
        this.connectionString = connectionString;
        connection = Open();
    }

    public void Dispose()
    {
        // On another connection, because statements that are still open here keep a table in use
        connection.Dispose();
        using var c = Open();
        foreach (var drop in Enumerable.Reverse(drops))
        {
            using var command = new OdbcCommand(drop, c);
            command.ExecuteNonQuery();
        }
    }

    // ── Helpers ─────────────────────────────────────────────────────────────

    OdbcConnection Open()
    {
        var c = new OdbcConnection(connectionString);
        c.Open();
        return c;
    }

    static OdbcCommand Command(OdbcConnection c, string sql, params object[] values)
    {
        var command = new OdbcCommand(sql, c);
        foreach (var value in values) command.Parameters.AddWithValue("p", value ?? DBNull.Value);
        return command;
    }

    int Execute(string sql, params object[] values)
    {
        using var command = Command(connection, sql, values);
        return command.ExecuteNonQuery();
    }

    object Value(string sql, params object[] values)
    {
        using var command = Command(connection, sql, values);
        return command.ExecuteScalar();
    }

    void Create(string kind, string name, string definition)
    {
        // Left over from a run that was stopped
        try { Execute($"DROP {kind} {name}"); } catch (OdbcException) { }
        Execute($"CREATE {kind} {name} {definition}");
        drops.Add($"DROP {kind} {name}");
    }

    static void Equal(object expected, object actual, string what = "")
    {
        var same = expected is byte[] a && actual is byte[] b ? a.AsSpan().SequenceEqual(b) : Equals(expected, actual);
        if (!same) throw new Exception($"{what}: expected {Show(expected)}, got {Show(actual)}");
    }

    static string Show(object value)
    {
        var text = value switch { null => "null", byte[] b => Convert.ToHexString(b), _ => value.ToString() };
        return $"{(text.Length > 100 ? text[..100] + "..." : text)} ({value?.GetType().Name})";
    }

    static void Fails(string state, Action action, string what = "")
    {
        try { action(); }
        catch (OdbcException e)
        {
            Equal(state, e.Errors[0].SQLState, $"{what}: SQLSTATE of {e.Message}");
            return;
        }
        throw new Exception($"{what}: no error, {state} was expected");
    }

    void RoundTrip(string type, params object[] values)
    {
        Create("TABLE", "DOTNET_TEST", $"(ID INTEGER, V {type})");
        for (var i = 0; i <= values.Length; ++i)
        {
            var value = i < values.Length ? values[i] : DBNull.Value;
            Execute("INSERT INTO DOTNET_TEST VALUES (?, ?)", i, value);
            Equal(value, Value("SELECT V FROM DOTNET_TEST WHERE ID = ?", i), type);
        }
        Equal(values.Length + 1, Convert.ToInt32(Value("SELECT COUNT(*) FROM DOTNET_TEST")));
        Execute(drops[^1]);
        drops.RemoveAt(drops.Count - 1);
    }

    // ── Values ──────────────────────────────────────────────────────────────

    public void Numbers()
    {
        RoundTrip("SMALLINT", (short)0, short.MinValue, short.MaxValue);
        RoundTrip("INTEGER", int.MinValue, int.MaxValue);
        RoundTrip("BIGINT", long.MinValue, long.MaxValue);
        RoundTrip("NUMERIC(18,4)", 0.0001m, -12345678901234.5678m);
        RoundTrip("DECIMAL(9,2)", -0.01m, 1234567.89m);
        RoundTrip("DOUBLE PRECISION", 0.1, -1.5e300);
    }

    public void Dates()
    {
        RoundTrip("DATE", new DateTime(2024, 2, 29), new DateTime(1, 1, 1), new DateTime(9999, 12, 31));
        RoundTrip("TIMESTAMP", new DateTime(2024, 2, 29, 1, 2, 3), new DateTime(1900, 1, 1));
        Create("TABLE", "DOTNET_TIME", "(V TIME)");
        Execute("INSERT INTO DOTNET_TIME VALUES (?)", new TimeSpan(23, 59, 58));
        Equal(new TimeSpan(23, 59, 58), Value("SELECT V FROM DOTNET_TIME"));
    }

    public void Texts()
    {
        RoundTrip("VARCHAR(100)", "", "a", Text, " spaces ");
        RoundTrip("BLOB SUB_TYPE TEXT", "", "a", Text, string.Concat(Enumerable.Repeat(Text, 5000)));
        Equal("ü    ", Value("SELECT CAST(? AS CHAR(5)) FROM RDB$DATABASE", "ü"));
    }

    public void Binary()
    {
        var all = Enumerable.Range(0, 256).Select(i => (byte)i).ToArray();
        RoundTrip("BLOB SUB_TYPE BINARY", new byte[0], new byte[] { 0 }, all, Enumerable.Repeat(all, 500).SelectMany(b => b).ToArray());
        RoundTrip("VARCHAR(300) CHARACTER SET OCTETS", new byte[] { 0 }, all);
    }

    public void SeveralBlobsInARow()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER, A BLOB SUB_TYPE TEXT, B BLOB SUB_TYPE BINARY)");
        for (var i = 0; i < 5; ++i) Execute("INSERT INTO DOTNET_TEST VALUES (?, ?, ?)", i, Text + i, new[] { (byte)i });
        using var command = Command(connection, "SELECT ID, A, B FROM DOTNET_TEST ORDER BY ID");
        using var reader = command.ExecuteReader();
        for (var i = 0; i < 5; ++i)
        {
            Equal(true, reader.Read());
            Equal(i, reader.GetInt32(0));
            Equal(Text + i, reader.GetString(1));
            Equal(new[] { (byte)i }, reader.GetValue(2));
        }
        Equal(false, reader.Read());
    }

    public void BlobInPieces()
    {
        Create("TABLE", "DOTNET_TEST", "(B BLOB SUB_TYPE BINARY)");
        var bytes = Enumerable.Range(0, 10000).Select(i => (byte)(i * 7)).ToArray();
        Execute("INSERT INTO DOTNET_TEST VALUES (?)", bytes);
        using var command = Command(connection, "SELECT B FROM DOTNET_TEST");
        using var reader = command.ExecuteReader(CommandBehavior.SequentialAccess);
        Equal(true, reader.Read());
        var read = new List<byte>();
        var piece = new byte[777];
        for (long n; (n = reader.GetBytes(0, read.Count, piece, 0, piece.Length)) > 0;) read.AddRange(piece.Take((int)n));
        Equal(bytes, read.ToArray());
    }

    // ── Statements ──────────────────────────────────────────────────────────

    public void PreparedStatement()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER, V VARCHAR(20))");
        using var command = new OdbcCommand("INSERT INTO DOTNET_TEST VALUES (?, ?)", connection);
        command.Parameters.Add("id", OdbcType.Int);
        command.Parameters.Add("v", OdbcType.NVarChar, 20);
        command.Prepare();
        for (var i = 0; i < 20; ++i)
        {
            command.Parameters[0].Value = i;
            command.Parameters[1].Value = i % 2 == 0 ? "é" + i : DBNull.Value;
            Equal(1, command.ExecuteNonQuery());
        }
        Equal(10, Convert.ToInt32(Value("SELECT COUNT(*) FROM DOTNET_TEST WHERE V STARTING WITH ?", "é")));
        Equal(20, Execute("UPDATE DOTNET_TEST SET V = 'x'"));
        Equal(0, Execute("DELETE FROM DOTNET_TEST WHERE ID < 0"));
    }

    public void Description()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER NOT NULL PRIMARY KEY, V VARCHAR(20), N NUMERIC(9,2))");
        using var command = Command(connection, "SELECT ID, V, N AS TOTAL FROM DOTNET_TEST");
        using var reader = command.ExecuteReader(CommandBehavior.KeyInfo);
        Equal("ID,V,TOTAL", string.Join(",", Enumerable.Range(0, 3).Select(reader.GetName)));
        Equal(typeof(decimal), reader.GetFieldType(2));
        var rows = reader.GetSchemaTable().Rows;
        Equal(true, rows[0]["IsKey"]);
        Equal(false, rows[0]["AllowDBNull"]);
        Equal(40, rows[1]["ColumnSize"], "ColumnSize, 20 characters of up to two UTF-16 units");
        Equal((short)2, rows[2]["NumericScale"]);
    }

    public void Procedures()
    {
        Create("PROCEDURE", "DOTNET_PROC", "(N INTEGER) RETURNS (R INTEGER, S VARCHAR(20)) AS BEGIN R = N * 2; S = 'é' || N; END");
        using var command = new OdbcCommand("{call DOTNET_PROC(?, ?, ?)}", connection);
        command.Parameters.AddWithValue("n", 21);
        command.Parameters.Add("r", OdbcType.Int).Direction = ParameterDirection.Output;
        command.Parameters.Add("s", OdbcType.NVarChar, 20).Direction = ParameterDirection.Output;
        command.ExecuteNonQuery();
        Equal(42, command.Parameters[1].Value);
        Equal("é21", command.Parameters[2].Value);

        using var derived = new OdbcCommand("DOTNET_PROC", connection) { CommandType = CommandType.StoredProcedure };
        OdbcCommandBuilder.DeriveParameters(derived);
        Equal("N Input,R Output,S Output", string.Join(",", derived.Parameters.Cast<OdbcParameter>().Select(p => $"{p.ParameterName} {p.Direction}")));
    }

    // What data grids do: read a table, change it, and write the changes back
    public void DataAdapter()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER NOT NULL PRIMARY KEY, V VARCHAR(20), N NUMERIC(9,2), T TIMESTAMP)");
        for (var i = 1; i <= 3; ++i) Execute("INSERT INTO DOTNET_TEST VALUES (?, ?, ?, ?)", i, "é", 1.5m, new DateTime(2024, 1, i));
        using var adapter = new OdbcDataAdapter("SELECT * FROM DOTNET_TEST ORDER BY ID", connection) { MissingSchemaAction = MissingSchemaAction.AddWithKey };
        using var builder = new OdbcCommandBuilder(adapter);
        var table = new DataTable();
        Equal(3, adapter.Fill(table));
        table.Rows[0]["V"] = Text[..5];
        table.Rows[1].Delete();
        table.Rows.Add(4, DBNull.Value, -2.25m, DBNull.Value);
        Equal(3, adapter.Update(table));
        var again = new DataTable();
        adapter.Fill(again);
        Equal("1 Grüße 1.50|3 é 1.50|4  -2.25", string.Join("|", again.Rows.Cast<DataRow>().Select(r => FormattableString.Invariant($"{r["ID"]} {r["V"]} {r["N"]:0.00}"))));
        // A row that somebody else has changed
        table.Rows[0]["V"] = "mine";
        Execute("UPDATE DOTNET_TEST SET V = 'other' WHERE ID = 1");
        try { adapter.Update(table); }
        catch (DBConcurrencyException) { return; }
        throw new Exception("the change of another program was overwritten");
    }

    public void Catalog()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER NOT NULL PRIMARY KEY, V VARCHAR(20))");
        Create("VIEW", "DOTNET_VIEW", "AS SELECT ID FROM DOTNET_TEST");
        List<string> Names(string collection, string column, params string[] restrictions) =>
            connection.GetSchema(collection, restrictions).Rows.Cast<DataRow>().Select(r => r[column].ToString()).ToList();
        Equal(true, Names("Tables", "TABLE_NAME").Contains("DOTNET_TEST"), "Tables");
        Equal(true, Names("Views", "TABLE_NAME").Contains("DOTNET_VIEW"), "Views");
        Equal("ID,V", string.Join(",", Names("Columns", "COLUMN_NAME", null, null, "DOTNET_TEST")), "Columns");
        Equal(true, Names("Indexes", "COLUMN_NAME", null, null, "DOTNET_TEST").Contains("ID"), "Indexes");
        Equal(true, Names("DataTypes", "TypeName").Contains("INTEGER"), "DataTypes");
        Equal(1, connection.GetSchema("DataSourceInformation").Rows.Count, "DataSourceInformation");
    }

    // ── Transactions ────────────────────────────────────────────────────────

    // MON$ISOLATION_MODE: 0 consistency, 1 concurrency (snapshot), 2 to 4 kinds of read committed
    public void IsolationLevels()
    {
        foreach (var (level, snapshot) in new[] {
            (IsolationLevel.Unspecified, false), (IsolationLevel.ReadCommitted, false),
            (IsolationLevel.RepeatableRead, true), (IsolationLevel.Snapshot, true) })
        {
            using var c = Open();
            using var transaction = c.BeginTransaction(level);
            using var command = new OdbcCommand("SELECT MON$ISOLATION_MODE FROM MON$TRANSACTIONS WHERE MON$TRANSACTION_ID = CURRENT_TRANSACTION", c, transaction);
            var mode = Convert.ToInt32(command.ExecuteScalar());
            Equal(snapshot, mode == 1, $"{level}, mode {mode}");
            Equal(false, mode == 0, $"{level}, mode {mode}");
            transaction.Commit();
        }
    }

    public void SnapshotSeesNoChanges()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER)");
        using var other = Open();
        using var transaction = other.BeginTransaction(IsolationLevel.Snapshot);
        using var count = new OdbcCommand("SELECT COUNT(*) FROM DOTNET_TEST", other, transaction);
        Equal(0, Convert.ToInt32(count.ExecuteScalar()));
        Execute("INSERT INTO DOTNET_TEST VALUES (1)");
        Equal(0, Convert.ToInt32(count.ExecuteScalar()));
        transaction.Commit();
        using var after = new OdbcCommand("SELECT COUNT(*) FROM DOTNET_TEST", other);
        Equal(1, Convert.ToInt32(after.ExecuteScalar()));
    }

    public void CommitAndRollback()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER)");
        foreach (var commit in new[] { false, true })
        {
            using var transaction = connection.BeginTransaction();
            using var command = new OdbcCommand("INSERT INTO DOTNET_TEST VALUES (1)", connection, transaction);
            command.ExecuteNonQuery();
            if (commit) transaction.Commit(); else transaction.Rollback();
            using var other = Open();
            using var count = new OdbcCommand("SELECT COUNT(*) FROM DOTNET_TEST", other);
            Equal(commit ? 1 : 0, Convert.ToInt32(count.ExecuteScalar()));
        }
    }

    // On Windows, connections come from a pool: the next user must not see anything of the last one
    public void ReopenedConnections()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER)");
        for (var i = 0; i < 20; ++i)
        {
            using var c = Open();
            using (var check = new OdbcCommand("SELECT RDB$GET_CONTEXT('USER_SESSION', 'DOTNET') FROM RDB$DATABASE", c))
                if (IsFirebird4(c)) Equal(DBNull.Value, check.ExecuteScalar(), $"connection {i}");
            using (var set = new OdbcCommand("SELECT RDB$SET_CONTEXT('USER_SESSION', 'DOTNET', 'x') FROM RDB$DATABASE", c)) set.ExecuteScalar();
            // Closed without an end of the transaction, which must be undone
            var transaction = c.BeginTransaction();
            using var insert = new OdbcCommand("INSERT INTO DOTNET_TEST VALUES (1)", c, transaction);
            insert.ExecuteNonQuery();
        }
        Equal(0, Convert.ToInt32(Value("SELECT COUNT(*) FROM DOTNET_TEST")));
    }

    static bool IsFirebird4(OdbcConnection c) => int.Parse(c.ServerVersion.Split('.')[0]) >= 4;

    // ── Errors and threads ──────────────────────────────────────────────────

    public void Errors()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER NOT NULL PRIMARY KEY)");
        Execute("INSERT INTO DOTNET_TEST VALUES (1)");
        Fails("23000", () => Execute("INSERT INTO DOTNET_TEST VALUES (1)"), "duplicate key");
        Fails("42S02", () => Execute("SELECT * FROM NO_SUCH_TABLE"), "unknown table");
        Fails("42000", () => Execute("SELEC 1"), "syntax");
        Fails("22012", () => Value("SELECT 1 / 0 FROM RDB$DATABASE"), "division by zero");
        Equal(1, Value("SELECT ID FROM DOTNET_TEST"));
    }

    public void CommandTimeout()
    {
        using var command = new OdbcCommand("EXECUTE BLOCK RETURNS (N BIGINT) AS BEGIN N = 0; WHILE (N < 100000000000) DO N = N + 1; SUSPEND; END", connection) { CommandTimeout = 1 };
        var watch = System.Diagnostics.Stopwatch.StartNew();
        Fails("HYT00", () => command.ExecuteScalar());
        Equal(true, watch.Elapsed.TotalSeconds < 30, "in time");
        Equal(1, Value("SELECT 1 FROM RDB$DATABASE"));
    }

    public void Threads()
    {
        Create("TABLE", "DOTNET_TEST", "(ID INTEGER, V VARCHAR(20))");
        var errors = new System.Collections.Concurrent.ConcurrentQueue<Exception>();
        var threads = Enumerable.Range(0, 8).Select(t => new Thread(() =>
        {
            try
            {
                using var c = Open();
                for (var i = 0; i < 25; ++i)
                {
                    using var insert = Command(c, "INSERT INTO DOTNET_TEST VALUES (?, ?)", t * 1000 + i, "é" + i);
                    Equal(1, insert.ExecuteNonQuery());
                    using var select = Command(c, "SELECT V FROM DOTNET_TEST WHERE ID = ?", t * 1000 + i);
                    Equal("é" + i, select.ExecuteScalar());
                }
            }
            catch (Exception e) { errors.Enqueue(e); }
        })).ToList();
        threads.ForEach(t => t.Start());
        threads.ForEach(t => t.Join());
        if (!errors.IsEmpty) throw new AggregateException(errors);
        Equal(200, Convert.ToInt32(Value("SELECT COUNT(*) FROM DOTNET_TEST")));
    }
}
