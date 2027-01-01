<#
.Synopsis
	Build script for Firebird ODBC Driver (Invoke-Build)

.Description
	Tasks: clean, build, test, install, uninstall.

.Parameter Configuration
	Build configuration: Debug (default) or Release.

.Parameter Architecture
	Target architecture override for Windows. Only 'Win32' (x86) is used today;
	all other architectures are built natively by the host runner.
	Ignored on Linux and macOS. When set, passed to cmake as '-A <arch>'.

.Parameter Server
	Run the tests against a Firebird server on this computer, over TCP, instead of
	the embedded engine.

.Parameter Python
	Also run the tests in tests/python. They need Python 3 and install pyodbc from
	PyPI into an environment of their own in the build directory.

.Parameter DotNet
	Also run the tests in tests/dotnet. They need the .NET SDK 10 and get
	System.Data.Odbc from NuGet.

.Parameter Crusher
	Also check the driver with odbc-crusher, https://github.com/fdcastel/odbc-crusher,
	which is downloaded into the build directory. For x64 Windows and Linux.
#>

param(
	[ValidateSet('Debug', 'Release')]
	[string]$Configuration = 'Debug',

	[ValidateSet('', 'Win32')]
	[string]$Architecture = '',

	[ValidateSet('None', 'Asan', 'Tsan', 'Valgrind')]
	[string]$Sanitizer = 'None',

	[switch]$Server,

	[switch]$Python,

	[switch]$DotNet,

	[switch]$Crusher
)

# Detect OS
$IsWindowsOS = $IsWindows -or ($PSVersionTable.PSVersion.Major -le 5)
$IsLinuxOS = $IsLinux
$IsMacOSX = $IsMacOS

# Computed properties
$BuildDir = Join-Path $BuildRoot 'build'

$DriverName = if ($Configuration -eq 'Release') {
	'Firebird ODBC Driver'
} else {
	'Firebird ODBC Driver (Debug)'
}

if ($IsWindowsOS) {
	$DriverFileName = 'FirebirdODBC.dll'
	$DriverPath = Join-Path $BuildDir $Configuration $DriverFileName
} else {
	$DriverFileName = if ($IsMacOSX) { 'libOdbcFb.dylib' } else { 'libOdbcFb.so' }
	$DriverPath = Join-Path $BuildDir $DriverFileName
}

# Map build Architecture to PSFirebird RuntimeIdentifier (RID).
# Win32 → win-x86; all other architectures auto-detect from the host runner.
$FirebirdRid = switch ($Architecture) {
	'Win32' { 'win-x86' }
	default { '' }
}

# Where Firebird and the test databases go. The root of a macOS disk is read-only.
$TestRoot = if ($IsMacOSX) { '/tmp/fbodbc-tests' } else { '/fbodbc-tests' }

# Another port than the default, which may belong to a server that is installed here.
$ServerPort = 3055
$DatabaseHost = if ($Server) { "localhost/${ServerPort}:" } else { '' }

# Firebird version/branch for test databases.
# Read from environment (set by CI matrix) or fall back to defaults.
$FirebirdVersion = if ($env:FIREBIRD_VERSION) { $env:FIREBIRD_VERSION } else { '5.0.3' }
$FirebirdBranch  = if ($env:FIREBIRD_BRANCH)  { $env:FIREBIRD_BRANCH  } else { '' }

# Synopsis: Remove the build directory.
task clean {
	remove $BuildDir
}

# Synopsis: Build the driver and tests (default task).
task build {
	$cmakeArgs = @('-B', $BuildDir, '-S', $BuildRoot, "-DCMAKE_BUILD_TYPE=$Configuration", '-DBUILD_TESTING=ON')
	if ($IsWindowsOS -and $Architecture) {
		$cmakeArgs += @('-A', $Architecture)
	}
	if ($Sanitizer -ne 'None') {
		if ($IsWindowsOS) {
			print Yellow "WARNING: Sanitizer=$Sanitizer is not supported on Windows. Building without sanitizer."
		} else {
			switch ($Sanitizer) {
				'Asan'     { $cmakeArgs += '-DBUILD_WITH_ASAN=ON' }
				'Tsan'     { $cmakeArgs += '-DBUILD_WITH_TSAN=ON' }
				'Valgrind' { $cmakeArgs += '-DBUILD_WITH_VALGRIND=ON' }
			}
		}
	}
	exec { cmake @cmakeArgs }

	if ($IsWindowsOS) {
		exec { cmake --build $BuildDir --config $Configuration }
	} else {
		$jobs = 4
		try { $jobs = [int]$(if ($IsMacOSX) { sysctl -n hw.ncpu } else { nproc }) } catch {}
		exec { cmake --build $BuildDir --config $Configuration -- "-j$jobs" }
	}

	assert (Test-Path $DriverPath) "Driver not found at: $DriverPath"
}

# Synopsis: Create Firebird test databases.
task build-test-databases {
	$fbVersion = $FirebirdVersion
	# Env path distinguishes version builds from snapshot builds to avoid stale cache.
	$envPath = if ($FirebirdBranch) { "$TestRoot/snapshot-$FirebirdBranch" } else { "$TestRoot/fb$($fbVersion -replace '\.','')" }
	$dbPathUtf8 = "$TestRoot/TEST.FB50.FDB"
	$dbPathIso = "$TestRoot/TEST-ISO.FB50.FDB"
	$dbPathIsoUtf8 = "$TestRoot/TEST-ISO-UTF8.FB50.FDB"
	$dbPathWin = "$TestRoot/TEST-WIN1252.FB50.FDB"
	$dbPathNone = "$TestRoot/TEST-NONE.FB50.FDB"

	if ($IsLinuxOS) {
		exec { sudo mkdir -p '/fbodbc-tests' }
		exec { sudo chmod 777 '/fbodbc-tests' }
	} else {
		New-Item -ItemType Directory -Path $TestRoot -Force | Out-Null
	}

	Import-Module PSFirebird

	# Create or reuse Firebird environment
	$fbExtraParams = @{}
	if ($FirebirdRid) {
		$fbExtraParams['RuntimeIdentifier'] = $FirebirdRid
		print Cyan "Using Firebird RID: $FirebirdRid"
	}
	if ($FirebirdBranch) {
		$fbExtraParams['Branch'] = $FirebirdBranch
		print Cyan "Using Firebird snapshot branch: $FirebirdBranch"
	} else {
		$fbExtraParams['Version'] = $fbVersion
	}

	if (Test-Path (Join-Path $envPath 'firebird.msg')) {
		$fb = Get-FirebirdEnvironment -Path $envPath
		print Green "Reusing existing Firebird environment: $envPath"
	} elseif ($IsMacOSX) {
		Expand-MacFirebird -Path $envPath
		$fb = Get-FirebirdEnvironment -Path $envPath
		print Green "Firebird environment created: $envPath"
	} else {
		$fb = New-FirebirdEnvironment -Path $envPath -Force @fbExtraParams
		print Green "Firebird environment created: $envPath"
	}

	Set-GarbageCollection $fb

	# Stop any running Firebird processes so database files can be replaced
	if ($IsWindowsOS) {
		Get-Service -Name 'FirebirdServer*' -ErrorAction SilentlyContinue |
			Where-Object Status -eq 'Running' |
			Stop-Service -Force -ErrorAction SilentlyContinue
	}
	$fbProcs = Get-Process -Name 'firebird' -ErrorAction SilentlyContinue
	if ($fbProcs) {
		$fbProcs | Stop-Process -Force -ErrorAction SilentlyContinue
		$fbProcs | Wait-Process -Timeout 10 -ErrorAction SilentlyContinue
	}
	if ($IsLinuxOS) {
		sudo pkill -f firebird 2>$null
		Start-Sleep -Seconds 2
	}

	New-FirebirdDatabase -Database $dbPathUtf8 -Environment $fb -Force
	print Green "UTF8 database created: $dbPathUtf8"

	New-FirebirdDatabase -Database $dbPathIso -Environment $fb -Charset ISO8859_1 -Force
	print Green "ISO8859_1 database created: $dbPathIso"

	New-FirebirdDatabase -Database $dbPathIsoUtf8 -Environment $fb -Charset ISO8859_1 -Force
	print Green "ISO8859_1 database for the UTF8 charset created: $dbPathIsoUtf8"

	New-FirebirdDatabase -Database $dbPathWin -Environment $fb -Charset WIN1252 -Force
	print Green "WIN1252 database created: $dbPathWin"

	New-FirebirdDatabase -Database $dbPathNone -Environment $fb -Charset NONE -Force
	print Green "NONE database created: $dbPathNone"

	# Waiting for the disk after every commit would take most of the time of the tests
	$gfix = "$($fb.GetIsqlPath())" -replace 'isql(\.exe)?$', 'gfix$1'
	foreach ($database in $dbPathUtf8, $dbPathIso, $dbPathIsoUtf8, $dbPathWin, $dbPathNone) {
		exec { & $gfix -write async -user SYSDBA $database }
	}

	# Determine client library path
	if ($IsWindowsOS) {
		$script:ClientPath = (Resolve-Path (Join-Path $fb.Path 'fbclient.dll')).Path
	} else {
		$clientName = if ($IsMacOSX) { 'libfbclient.dylib' } else { 'libfbclient.so' }
		$clientLib = Join-Path $fb.Path 'lib' $clientName
		if (-not (Test-Path $clientLib)) {
			$clientLib = Get-ChildItem -Path $fb.Path -Recurse -Filter "$clientName*" |
				Select-Object -First 1 -ExpandProperty FullName
		}
		$script:ClientPath = $clientLib
	}

	print Green "Client library: $script:ClientPath"

	if ($Server) {
		Start-TestServer $fb
	}
}

# In Firebird 3, 4 and 5 the garbage collector can still work on a table that is being
# dropped. Then it stops and leaves a page locked, and the tests wait for that page for ever:
# https://github.com/FirebirdSQL/firebird/issues/9189
# Without that thread, the connections remove the garbage themselves.
function Set-GarbageCollection($Environment) {
	if ($Environment.Version.Major -ge 6) { return }
	$config = Join-Path $Environment.Path 'firebird.conf'
	if (-not (Select-String -Path $config -Pattern '^\s*GCPolicy\s*=' -Quiet)) {
		Add-Content -Path $config -Value "`nGCPolicy = cooperative"
	}
	print Cyan "Garbage collection: $((Select-String -Path $config -Pattern '^\s*GCPolicy\s*=.*').Matches.Value)"
}

# The embedded engine needs no password, a server does.
function Start-TestServer($Environment) {
	$sql = if ($Environment.Version.Major -ge 4) {
		"CREATE OR ALTER USER SYSDBA PASSWORD 'masterkey';"
	} else {
		# In Firebird 3 only a new user fills an empty security database
		"CREATE USER SYSDBA PASSWORD 'masterkey';"
	}
	"$sql`nCOMMIT;" | & $Environment.GetIsqlPath() -quiet -user SYSDBA security.db

	$arguments = @('-p', $ServerPort)
	if ($IsWindowsOS) { $arguments = @('-a') + $arguments }
	# Without its own input the server may take ours for a connection from inetd
	$noInput = New-TemporaryFile
	$script:ServerPath = $Environment.GetServerPath()
	$program = $script:ServerPath
	if ($env:GITHUB_ACTIONS -and $IsLinuxOS) {
		# If it crashes, Show-ServerLog needs what is left of it
		sudo sysctl -q -w "kernel.core_pattern=$TestRoot/core.%p"
		$arguments = @('-c', "`"ulimit -c unlimited; exec '$program' $arguments`"")
		$program = 'bash'
	}
	$script:ServerProcess = Start-Process -FilePath $program -ArgumentList $arguments -RedirectStandardInput $noInput -PassThru
	$null = $script:ServerProcess.Handle	# or Windows forgets the exit code

	for ($i = 0; $i -lt 100; $i++) {
		try {
			[System.Net.Sockets.TcpClient]::new('localhost', $ServerPort).Dispose()
			print Green "Firebird server listens on port $ServerPort"
			return
		} catch {
			Start-Sleep -Milliseconds 200
		}
	}
	throw "The Firebird server doesn't listen on port $ServerPort"
}

# Prints whether the server still runs, the end of its log, and where it crashed.
function Show-ServerLog {
	$process = $script:ServerProcess
	if ($process.HasExited) {
		print Red "The Firebird server stopped at $($process.ExitTime.ToUniversalTime().ToString('HH:mm:ss')) UTC with exit code $($process.ExitCode)."
	} else {
		print Cyan 'The Firebird server is still running.'
	}

	# The programs are in the root of Firebird on Windows, and in bin elsewhere
	$folder = Split-Path $script:ServerPath
	$log = @($folder, (Split-Path $folder)) | ForEach-Object { Join-Path $_ 'firebird.log' } | Where-Object { Test-Path $_ } | Select-Object -First 1
	if ($log) {
		print Cyan "--- The last lines of $log ---"
		Get-Content $log -Tail 300 | Out-Host
	} else {
		print Cyan 'The Firebird server has written no log.'
	}

	$core = "$TestRoot/core.$($process.Id)"
	if ($IsLinuxOS -and (Test-Path $core)) {
		if (-not (Get-Command gdb -ErrorAction SilentlyContinue)) {
			sudo apt-get install -y gdb | Out-Null
		}
		print Cyan '--- Threads of the server when it crashed ---'
		sudo env DEBUGINFOD_URLS= gdb -batch -ex 'thread apply all backtrace 60' -ex 'info sharedlibrary' $script:ServerPath $core 2>&1 | Out-Host
	}
}

# Prints what every thread of the test programs that $Process has started, or is itself, is
# doing: twice, to tell a thread that waits from one that is busy.
function Show-Stacks($Process) {
	if ($env:GITHUB_ACTIONS -and $IsLinuxOS -and -not (Get-Command gdb -ErrorAction SilentlyContinue)) {
		sudo apt-get install -y gdb | Out-Null
	}
	foreach ($test in Get-Process -Name 'firebird_odbc*' -ErrorAction SilentlyContinue) {
		$ancestor = $test
		while ($ancestor -and $ancestor.Id -ne $Process.Id) { $ancestor = $ancestor.Parent }
		if (-not $ancestor) { continue }

		$id = $test.Id
		if ($IsWindowsOS) {
			$arch = if ($Architecture -eq 'Win32') { 'x86' } elseif ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'arm64' } else { 'x64' }
			$command = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\$arch\cdb.exe"
			$symbols = "$BuildDir\$Configuration;$BuildDir\tests\$Configuration;srv*$BuildDir\symbols*https://msdl.microsoft.com/download/symbols"
			$arguments = "-pv -p $id -lines -y `"$symbols`" -c `"~*kn 60;lm;qd`""
		} elseif ($IsMacOSX) {
			$command = 'sudo'
			$arguments = "-n sample $id 2 -mayDie"
		} else {
			# Only root may look at a process that isn't a child
			$command = 'sudo'
			$arguments = "-n env DEBUGINFOD_URLS= gdb -p $id -batch -ex `"thread apply all backtrace 60`" -ex `"info sharedlibrary`""
		}
		foreach ($time in 1, 2) {
			print Cyan "--- Threads of process $id, $time of 2 ---"
			$output = New-TemporaryFile
			$errors = New-TemporaryFile
			try {
				$debugger = Start-Process -FilePath $command -ArgumentList $arguments -NoNewWindow -PassThru `
					-RedirectStandardOutput $output -RedirectStandardError $errors
				if (-not $debugger.WaitForExit(120000)) {
					$debugger.Kill($true)
					print Red 'The debugger did not finish in time.'
				}
				Get-Content $output, $errors | Out-Host
			} catch {
				print Red "The threads cannot be shown: $_"
			}
		}
	}
}

# Fails if a check fails that is not in known-failures.txt, or if one of those passes.
function Invoke-Crusher($ConnectionString) {
	$version = '0.8.0'
	if ($IsWindowsOS) {
		$archive = 'odbc-crusher-windows-x64.zip'
		$hash = '110B6F4AAB0E67D07E79566EED04BC9D0C560295C03C24DACF04CC918D2F3B86'
	} else {
		$archive = 'odbc-crusher-linux-x64.tar.gz'
		$hash = 'E8119595EB8C57FA5ED2BE270B88D102AFAB426B68E0FE7C3BE5DD07D9054A0B'
	}

	$directory = Join-Path $BuildDir "odbc-crusher-$version"
	New-Item -ItemType Directory -Path $directory -Force | Out-Null
	$archivePath = Join-Path $directory $archive
	if (-not (Test-Path $archivePath)) {
		Invoke-WebRequest "https://github.com/fdcastel/odbc-crusher/releases/download/v$version/$archive" -OutFile $archivePath -MaximumRetryCount 3 -RetryIntervalSec 5
	}
	assert ((Get-FileHash $archivePath -Algorithm SHA256).Hash -eq $hash) "$archive is not the expected file"
	if ($IsWindowsOS) {
		Expand-Archive $archivePath -DestinationPath $directory -Force
	} else {
		exec { tar -xzf $archivePath -C $directory }
	}

	$report = Join-Path $directory 'report.json'
	Remove-Item $report -ErrorAction SilentlyContinue
	# 1 = a check failed, which is decided below. Other codes: it could not run.
	exec { & (Join-Path $directory 'odbc-crusher') $ConnectionString -v -f $report | Out-Host } (0, 1)

	$result = Get-Content $report -Raw | ConvertFrom-Json
	assert $result.complete 'odbc-crusher did not finish'
	# A crash of the driver is reported as an ERROR of its category
	$failed = @($result.categories.tests | Where-Object status -in 'FAIL', 'ERROR' | ForEach-Object test_name | Sort-Object -Unique)
	$known = @(Get-Content (Join-Path $BuildRoot 'tests/odbc-crusher/known-failures.txt') | Where-Object { $_ -match '^\w' } | ForEach-Object Trim)
	$new = @($failed | Where-Object { $_ -notin $known })
	$fixed = @($known | Where-Object { $_ -notin $failed })
	assert (-not $new) "odbc-crusher: failed checks: $($new -join ', ')"
	assert (-not $fixed) "odbc-crusher: remove from known-failures.txt, no longer failing: $($fixed -join ', ')"
	print Green "odbc-crusher: $($result.summary.passed) checks passed, $($known.Count) known failure(s)."
}

# Synopsis: Run the test suite.
task test build, build-test-databases, install, {
	if (-not $env:FIREBIRD_ODBC_CONNECTION) {
		print Yellow 'WARNING: FIREBIRD_ODBC_CONNECTION environment variable is not set. Using built-in connection strings.'
	}

	# Set sanitizer runtime options
	if ($Sanitizer -eq 'Asan' -and -not $IsWindowsOS) {
		$env:ASAN_OPTIONS = 'detect_leaks=1:halt_on_error=1:print_stats=1'
		$env:LSAN_OPTIONS = "suppressions=$(Join-Path $BuildRoot 'lsan.supp')"
		print Cyan "ASAN_OPTIONS=$env:ASAN_OPTIONS"
	}

	if ($Sanitizer -eq 'Tsan' -and -not $IsWindowsOS) {
		# Without the search for deadlocks: Firebird's engine makes it stop with an internal error
		$env:TSAN_OPTIONS = "halt_on_error=1:exitcode=66:detect_deadlocks=0:suppressions=$(Join-Path $BuildRoot 'tsan.supp')"
		print Cyan "TSAN_OPTIONS=$env:TSAN_OPTIONS"
	}

	# Test suites that exercise charset/encoding-sensitive code paths.
	$charsetSensitiveSuites = @(
		'WCharTest'
		'DataTypeTest'
		'CatalogTest'
		'CatalogFunctionsTest'
		'DescRecTest'
		'TypeInfoTest'
		'BlobTest'
		'ResultConversionsTest'
		'ParamConversionsTest'
		'EscapeSequenceTest'
	)
	$charsetFilter = ($charsetSensitiveSuites | ForEach-Object { "$_.*" }) -join ':'

	# Without a filter, a configuration runs the full suite. Valgrind is about 20 times
	# slower, there the other character sets only run the suites that depend on them.
	$otherFilter = if ($Sanitizer -eq 'Valgrind') { $charsetFilter } else { '*' }

	# CTest starts a process for each test. With Firebird 3 on Windows, starting one sometimes
	# takes 5 seconds longer, and the 970 tests don't end in time. There all run in one process.
	$mainFilter = if ($IsWindowsOS -and $FirebirdVersion -like '3.*') { '*' } else { $null }

	$testConfigs = @(
		@{ Database = "$TestRoot/TEST.FB50.FDB";     Charset = 'UTF8';      Label = 'UTF8 database, UTF8 charset';          Filter = $mainFilter }
		@{ Database = "$TestRoot/TEST-ISO.FB50.FDB"; Charset = 'ISO8859_1'; Label = 'ISO8859_1 database, ISO8859_1 charset'; Filter = $otherFilter }
		@{ Database = "$TestRoot/TEST-ISO-UTF8.FB50.FDB"; Charset = 'UTF8';      Label = 'ISO8859_1 database, UTF8 charset';      Filter = $charsetFilter }
		@{ Database = "$TestRoot/TEST-WIN1252.FB50.FDB"; Charset = 'WIN1252'; Label = 'WIN1252 database, WIN1252 charset'; Filter = $otherFilter }
		@{ Database = "$TestRoot/TEST-NONE.FB50.FDB"; Charset = 'NONE';     Label = 'NONE database, NONE charset';          Filter = $otherFilter }
	)

	$testExe = if ($IsWindowsOS) {
		Join-Path $BuildDir 'tests' $Configuration 'firebird_odbc_tests.exe'
	} else {
		Join-Path $BuildDir 'tests' 'firebird_odbc_tests'
	}

	# ThreadSanitizer is for the tests with several threads
	if ($Sanitizer -eq 'Tsan') {
		$testConfigs = @($testConfigs[0])
		$testConfigs[0].Filter = 'ThreadTest.*:AsyncTest.*:AsyncConnectionTest.*:NotificationTest.*:FirstConnectionsTest.*:Cancel*:NetworkTest.SeveralClients'
	}

	# These tests disturb the others when all use the same server. There they run alone, after them.
	$killingTests = @('CommitFirst/LostConnectionTest.', 'DtcTest.LostWork')
	$aloneConfigs = @()
	if ($DatabaseHost -and $Sanitizer -ne 'Tsan') {
		$aloneConfigs = @($testConfigs | Where-Object { -not $_.Filter -or $_.Filter -eq '*' })
	}

	# Every configuration has a database of its own, so they all run at the same time.
	$runs = foreach ($cfg in $testConfigs) {
		if ($Sanitizer -eq 'Valgrind' -and -not $IsWindowsOS) {
			# Run the test executable once under Valgrind. CTest would start a new
			# Valgrind process for each test, which is far slower.
			$command = 'valgrind'
			$arguments = @(
				'--leak-check=full'
				'--keep-debuginfo=yes'	# or valgrind.supp cannot tell unloaded libraries
				'--show-leak-kinds=definite'
				'--errors-for-leak-kinds=definite'
				'--num-callers=25'
				# Without it a busy thread can keep the timer of a query timeout waiting
				'--fair-sched=yes'
				'--error-exitcode=1'
				"--suppressions=$(Join-Path $BuildRoot 'valgrind.supp')"
				$testExe
				"--gtest_filter=$(if ($cfg.Filter) { $cfg.Filter } else { '*' })"
			)
		} elseif ($cfg.Filter) {
			# In one process, which is much faster than CTest with a process for each test
			$command = $testExe
			# The tests of distributed transactions don't depend on the character set, and
			# hang when they share a process: only the UTF8 configuration runs them, with CTest.
			$excluded = @()
			if ($cfg.Filter -eq '*') { $excluded += 'DtcTest.*' }
			if ($aloneConfigs -contains $cfg) { $excluded += $killingTests | ForEach-Object { "$_*" } }
			$without = if ($excluded) { '-' + ($excluded -join ':') } else { '' }
			$arguments = @("--gtest_filter=$($cfg.Filter)$without")
		} else {
			# The primary (UTF8) configuration
			$command = 'ctest'
			$arguments = @('--test-dir', $BuildDir, '-C', $Configuration, '--output-on-failure')
			if ($aloneConfigs) { $arguments += @('-E', (($killingTests | ForEach-Object { [regex]::Escape($_) }) -join '|')) }
		}

		$env:FIREBIRD_ODBC_CONNECTION = "Driver={$DriverName};Database=$DatabaseHost$($cfg.Database);UID=SYSDBA;PWD=masterkey;CHARSET=$($cfg.Charset);CLIENT=$script:ClientPath"
		$output = New-TemporaryFile
		$errors = New-TemporaryFile
		# Some tests look for the driver relative to the working directory.
		$started = Get-Date
		$process = Start-Process -FilePath $command -ArgumentList ($arguments | ForEach-Object { "`"$_`"" }) `
			-WorkingDirectory (Join-Path $BuildDir 'tests') -NoNewWindow -PassThru `
			-RedirectStandardOutput $output -RedirectStandardError $errors
		$null = $process.Handle	# or Windows forgets the exit code
		@{ Label = $cfg.Label; Connection = $env:FIREBIRD_ODBC_CONNECTION; Started = $started; Process = $process; Output = $output; Errors = $errors }
	}

	# Before the time limit of the CI job, which would discard the output
	$deadline = (Get-Date).AddMinutes(15)
	$failed = @()
	foreach ($run in $runs) {
		$remaining = [Math]::Max(0, [int]($deadline - (Get-Date)).TotalMilliseconds)
		$finished = $run.Process.WaitForExit($remaining)
		if (-not $finished) {
			print Red "Not finished in time: $($run.Label)"
			Show-Stacks $run.Process
			$run.Process.Kill($true)
			$run.Process.WaitForExit()
		}

		print Cyan "--- Test run: $($run.Label) ---"
		print Cyan "    Connection: $($run.Connection)"
		Get-Content $run.Output, $run.Errors | Out-Host
		if (-not $finished) {
			print Red "Stopped, because it didn't finish in time: $($run.Label)"
			$failed += $run.Label
		} elseif ($run.Process.ExitCode -ne 0) {
			print Red "Failed with exit code $($run.Process.ExitCode): $($run.Label)"
			$failed += $run.Label
		} else {
			print Green "Passed in $([int]($run.Process.ExitTime - $run.Started).TotalSeconds) s: $($run.Label)"
		}
	}
	foreach ($cfg in $testConfigs) {
		$aloneTests = @()
		if ($aloneConfigs -contains $cfg) { $aloneTests += $killingTests }
		# Those that the UTF8 configuration left out because it ran in one process
		if ($mainFilter -and $cfg -eq $testConfigs[0]) { $aloneTests += 'DtcTest.' }
		if (-not $aloneTests) { continue }
		print Cyan "--- Tests that run alone: $($cfg.Label) ---"
		$env:FIREBIRD_ODBC_CONNECTION = "Driver={$DriverName};Database=$DatabaseHost$($cfg.Database);UID=SYSDBA;PWD=masterkey;CHARSET=$($cfg.Charset);CLIENT=$script:ClientPath"
		# CTest starts a process for each test. The tests of distributed transactions hang without it.
		$pattern = ($aloneTests | ForEach-Object { [regex]::Escape($_) }) -join '|'
		& ctest --test-dir $BuildDir -C $Configuration --output-on-failure --timeout 120 --no-tests=error -R $pattern | Out-Host
		if ($LASTEXITCODE -ne 0) { $failed += "$($cfg.Label), tests that run alone" }
	}
	assert (-not $failed) "Failed test runs: $($failed -join '; ')"

	print Green "All $($runs.Count) test runs passed."

	if ($Python) {
		$env:FIREBIRD_ODBC_CONNECTION = "Driver={$DriverName};Database=$DatabaseHost$TestRoot/TEST.FB50.FDB;UID=SYSDBA;PWD=masterkey;CHARSET=UTF8;CLIENT=$script:ClientPath"
		print Cyan '--- Test run: pyodbc ---'
		$venv = Join-Path $BuildDir 'python'
		exec { python -m venv $venv }
		$venvPython = if ($IsWindowsOS) { Join-Path $venv 'Scripts/python.exe' } else { Join-Path $venv 'bin/python' }
		exec { & $venvPython -m pip install --quiet --disable-pip-version-check --only-binary ':all:' -r (Join-Path $BuildRoot 'tests/python/requirements.txt') }
		exec { & $venvPython (Join-Path $BuildRoot 'tests/python/test_pyodbc.py') }
	}

	if ($DotNet) {
		$env:FIREBIRD_ODBC_CONNECTION = "Driver={$DriverName};Database=$DatabaseHost$TestRoot/TEST.FB50.FDB;UID=SYSDBA;PWD=masterkey;CHARSET=UTF8;CLIENT=$script:ClientPath"
		print Cyan '--- Test run: .NET ---'
		$output = Join-Path $BuildDir 'dotnet'
		exec { dotnet build (Join-Path $BuildRoot 'tests/dotnet') --configuration Release --artifacts-path $output --nologo }
		exec { dotnet (Join-Path $output 'bin/dotnet-tests/release/dotnet-tests.dll') }
	}

	if ($Crusher) {
		$env:FIREBIRD_ODBC_CONNECTION = "Driver={$DriverName};Database=$DatabaseHost$TestRoot/TEST.FB50.FDB;UID=SYSDBA;PWD=masterkey;CHARSET=UTF8;CLIENT=$script:ClientPath"
		print Cyan '--- Test run: odbc-crusher ---'
		Invoke-Crusher $env:FIREBIRD_ODBC_CONNECTION
	}

	if ($script:ServerProcess) {
		$script:ServerProcess | Stop-Process -Force
		$script:ServerProcess = $null
	}
}

# Called at the end, also after an error. The server is stopped already if all tests passed.
Exit-Build {
	if ($script:ServerProcess) {
		try { Show-ServerLog } catch { print Red "The log of the server cannot be shown: $_" }
		$script:ServerProcess | Stop-Process -Force -ErrorAction SilentlyContinue
	}
}

# Synopsis: Register the ODBC driver on the system.
task install build, {
	if ($IsWindowsOS) {
		Install-WindowsDriver
	} elseif ($IsLinuxOS) {
		Install-LinuxDriver
	} elseif ($IsMacOSX) {
		Install-MacDriver
	} else {
		throw 'Unsupported OS. Only Windows, Linux and macOS are supported.'
	}
}

# Synopsis: Unregister the ODBC driver from the system.
task uninstall {
	if ($IsWindowsOS) {
		Uninstall-WindowsDriver
	} elseif ($IsLinuxOS) {
		Uninstall-LinuxDriver
	} elseif ($IsMacOSX) {
		Uninstall-MacDriver
	} else {
		throw 'Unsupported OS. Only Windows, Linux and macOS are supported.'
	}
}

# Synopsis: Build the driver and tests.
task . build

#region Windows

function Install-WindowsDriver {
	# 32-bit (x86) ODBC drivers must register under WOW6432Node so the
	# 32-bit ODBC Driver Manager can find them.
	$regBase = if ($Architecture -eq 'Win32') {
		'HKLM:\SOFTWARE\WOW6432Node\ODBC\ODBCINST.INI'
	} else {
		'HKLM:\SOFTWARE\ODBC\ODBCINST.INI'
	}
	$regPath = Join-Path $regBase $DriverName
	$driversPath = Join-Path $regBase 'ODBC Drivers'

	if (!(Test-Path $regPath)) {
		New-Item -Path $regBase -Name $DriverName -Force | Out-Null
	}

	Set-ItemProperty -Path $regPath -Name 'Driver' -Value $DriverPath -Type String -Force
	Set-ItemProperty -Path $regPath -Name 'Setup' -Value $DriverPath -Type String -Force
	Set-ItemProperty -Path $regPath -Name 'APILevel' -Value '1' -Type String -Force
	Set-ItemProperty -Path $regPath -Name 'ConnectFunctions' -Value 'YYY' -Type String -Force
	Set-ItemProperty -Path $regPath -Name 'DriverODBCVer' -Value '03.80' -Type String -Force
	# Seconds in the connection pool. WindowsPoolTest needs a pool.
	Set-ItemProperty -Path $regPath -Name 'CPTimeout' -Value '60' -Type String -Force
	# SQLDrivers of the driver lists only drivers with these. The setup of the driver writes them too.
	Set-ItemProperty -Path $regPath -Name 'FileExtns' -Value '*.fdb,*.gdb' -Type String -Force
	Set-ItemProperty -Path $regPath -Name 'FileUsage' -Value '0' -Type String -Force
	Set-ItemProperty -Path $regPath -Name 'SQLLevel' -Value '1' -Type String -Force

	if (!(Test-Path $driversPath)) {
		New-Item -Path $regBase -Name 'ODBC Drivers' -Force | Out-Null
	}
	Set-ItemProperty -Path $driversPath -Name $DriverName -Value 'Installed' -Type String -Force

	print Green "Driver '$DriverName' registered: $DriverPath"
}

function Uninstall-WindowsDriver {
	$regBase = if ($Architecture -eq 'Win32') {
		'HKLM:\SOFTWARE\WOW6432Node\ODBC\ODBCINST.INI'
	} else {
		'HKLM:\SOFTWARE\ODBC\ODBCINST.INI'
	}
	$regPath = Join-Path $regBase $DriverName
	$driversPath = Join-Path $regBase 'ODBC Drivers'

	if (Test-Path $regPath) {
		Remove-Item -Path $regPath -Recurse -Force
	}
	if (Test-Path $driversPath) {
		Remove-ItemProperty -Path $driversPath -Name $DriverName -ErrorAction SilentlyContinue
	}

	print Green "Driver '$DriverName' unregistered."
}

#endregion

#region Linux

function Install-LinuxDriver {
	$driverAbsPath = (Resolve-Path $DriverPath).Path
	$iniFile = Join-Path $BuildDir 'odbc_driver.ini'

	@"
[$DriverName]
Description = $DriverName
Driver = $driverAbsPath
Setup = $driverAbsPath
Threading = 0
FileUsage = 0
"@ | Set-Content -Path $iniFile

	# Write driver registration directly to /etc/odbcinst.ini.
	# Bypasses the odbcinst CLI tool which is unreliable on arm64 runners
	# (sudo's secure_path may not include /usr/bin).
	exec { bash -c "sudo cp '$iniFile' /etc/odbcinst.ini" }

	print Green "Driver '$DriverName' registered: $driverAbsPath"
}

function Uninstall-LinuxDriver {
	exec { bash -c "sudo rm -f /etc/odbcinst.ini" }

	print Green "Driver '$DriverName' unregistered."
}

#endregion

#region macOS

# PSFirebird has no macOS support, so unpack the official package here. Nothing
# is installed: the package would register and start a system-wide server.
function Expand-MacFirebird([string]$Path) {
	$arch = if ((uname -m) -eq 'arm64') { 'arm64' } else { 'x64' }
	$repo, $tag = if ($FirebirdBranch) {
		'FirebirdSQL/snapshots', "snapshot-$FirebirdBranch"
	} else {
		'FirebirdSQL/firebird', "v$FirebirdVersion"
	}

	$headers = @{}
	if ($env:API_GITHUB_ACCESS_TOKEN) { $headers['Authorization'] = "Bearer $env:API_GITHUB_ACCESS_TOKEN" }
	$release = Invoke-RestMethod "https://api.github.com/repos/$repo/releases/tags/$tag" -Headers $headers -MaximumRetryCount 3 -RetryIntervalSec 5
	$asset = $release.assets | Where-Object name -like "*-macos-$arch.pkg" | Select-Object -First 1
	assert $asset "No macOS $arch package in $repo $tag"
	print Cyan "Downloading $($asset.name)"

	$work = Join-Path ([IO.Path]::GetTempPath()) "firebird-pkg-$PID"
	New-Item -ItemType Directory -Path $work -Force | Out-Null
	try {
		$pkg = Join-Path $work 'firebird.pkg'
		Invoke-WebRequest $asset.browser_download_url -OutFile $pkg -MaximumRetryCount 3 -RetryIntervalSec 5
		if ($asset.digest) {
			$expected = $asset.digest -replace '^sha256:', ''
			assert ((Get-FileHash $pkg -Algorithm SHA256).Hash -eq $expected) "Checksum mismatch for $($asset.name)"
		}
		exec { pkgutil --expand-full $pkg "$work/expanded" }
		$resources = "$work/expanded/Firebird.pkg/Payload/Versions/A/Resources"
		assert (Test-Path "$resources/firebird.msg") "Unexpected layout of $($asset.name)"
		exec { ditto $resources $Path }

		# The libraries of Firebird 5.0.4 do not say where the others are, so they
		# only load into Firebird's own programs. Add the path, as Firebird 6 does.
		foreach ($library in Get-ChildItem "$Path/lib/libfbclient.dylib", "$Path/plugins/*.dylib", "$Path/intl/*.dylib") {
			if (-not ((otool -l $library.FullName) -match 'LC_RPATH')) {
				if ($library.Name -eq 'libfbclient.dylib') {
					# This one has no room for another path, only for a changed one.
					exec { install_name_tool -change '@rpath/lib/libtommath.dylib' '@loader_path/libtommath.dylib' $library.FullName }
				} else {
					exec { install_name_tool -add_rpath '@loader_path/..' $library.FullName }
				}
				exec { codesign --force --sign - $library.FullName }
			}
		}
	} finally {
		Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
	}
}

function Install-MacDriver {
	$driverAbsPath = (Resolve-Path $DriverPath).Path
	$iniFile = Join-Path $BuildDir 'odbc_driver.ini'

	@"
[$DriverName]
Description = $DriverName
Driver = $driverAbsPath
Setup = $driverAbsPath
Threading = 0
"@ | Set-Content -Path $iniFile

	# Homebrew's odbcinst.ini belongs to the user and may list other drivers.
	exec { odbcinst -i -d -r -f $iniFile }

	print Green "Driver '$DriverName' registered: $driverAbsPath"
}

function Uninstall-MacDriver {
	exec { odbcinst -u -d -n $DriverName }

	print Green "Driver '$DriverName' unregistered."
}

#endregion
