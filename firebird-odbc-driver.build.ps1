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
	Ignored on Linux. When set, passed to cmake as '-A <arch>'.
#>

param(
	[ValidateSet('Debug', 'Release')]
	[string]$Configuration = 'Debug',

	[ValidateSet('', 'Win32')]
	[string]$Architecture = '',

	[ValidateSet('None', 'Asan', 'Valgrind')]
	[string]$Sanitizer = 'None'
)

# Detect OS
$IsWindowsOS = $IsWindows -or ($PSVersionTable.PSVersion.Major -le 5)
$IsLinuxOS = $IsLinux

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
	$DriverFileName = 'libOdbcFb.so'
	$DriverPath = Join-Path $BuildDir $DriverFileName
}

# Map build Architecture to PSFirebird RuntimeIdentifier (RID).
# Win32 → win-x86; all other architectures auto-detect from the host runner.
$FirebirdRid = switch ($Architecture) {
	'Win32' { 'win-x86' }
	default { '' }
}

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
				'Valgrind' { $cmakeArgs += '-DBUILD_WITH_VALGRIND=ON' }
			}
		}
	}
	exec { cmake @cmakeArgs }

	if ($IsWindowsOS) {
		exec { cmake --build $BuildDir --config $Configuration }
	} else {
		$jobs = 4
		try { $jobs = [int](nproc) } catch {}
		exec { cmake --build $BuildDir --config $Configuration -- "-j$jobs" }
	}

	assert (Test-Path $DriverPath) "Driver not found at: $DriverPath"
}

# Synopsis: Create Firebird test databases.
task build-test-databases {
	$fbVersion = $FirebirdVersion
	# Env path distinguishes version builds from snapshot builds to avoid stale cache.
	$envPath = if ($FirebirdBranch) { "/fbodbc-tests/snapshot-$FirebirdBranch" } else { "/fbodbc-tests/fb$($fbVersion -replace '\.','')" }
	$dbPathUtf8 = '/fbodbc-tests/TEST.FB50.FDB'
	$dbPathIso = '/fbodbc-tests/TEST-ISO.FB50.FDB'

	if ($IsLinuxOS) {
		exec { sudo mkdir -p '/fbodbc-tests' }
		exec { sudo chmod 777 '/fbodbc-tests' }
	} else {
		New-Item -ItemType Directory -Path '/fbodbc-tests' -Force | Out-Null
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
	} else {
		$fb = New-FirebirdEnvironment -Path $envPath -Force @fbExtraParams
		print Green "Firebird environment created: $envPath"
	}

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

	# Determine client library path
	if ($IsWindowsOS) {
		$script:ClientPath = (Resolve-Path (Join-Path $fb.Path 'fbclient.dll')).Path
	} else {
		$clientLib = Join-Path $fb.Path 'lib' 'libfbclient.so'
		if (-not (Test-Path $clientLib)) {
			$clientLib = Get-ChildItem -Path $fb.Path -Recurse -Filter 'libfbclient.so*' |
				Select-Object -First 1 -ExpandProperty FullName
		}
		$script:ClientPath = $clientLib
	}

	print Green "Client library: $script:ClientPath"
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

	$testConfigs = @(
		@{ Database = '/fbodbc-tests/TEST.FB50.FDB';     Charset = 'UTF8';      Label = 'UTF8 database, UTF8 charset';          Filter = $null }
		@{ Database = '/fbodbc-tests/TEST-ISO.FB50.FDB'; Charset = 'ISO8859_1'; Label = 'ISO8859_1 database, ISO8859_1 charset'; Filter = $charsetFilter }
		@{ Database = '/fbodbc-tests/TEST-ISO.FB50.FDB'; Charset = 'UTF8';      Label = 'ISO8859_1 database, UTF8 charset';      Filter = $charsetFilter }
	)

	$passed = 0
	foreach ($cfg in $testConfigs) {
		$env:FIREBIRD_ODBC_CONNECTION = "Driver={$DriverName};Database=$($cfg.Database);UID=SYSDBA;PWD=masterkey;CHARSET=$($cfg.Charset);CLIENT=$script:ClientPath"
		print Cyan "--- Test run: $($cfg.Label) ---"
		print Cyan "    Connection: $env:FIREBIRD_ODBC_CONNECTION"

		$testExe = if ($IsWindowsOS) {
			Join-Path $BuildDir 'tests' $Configuration 'firebird_odbc_tests.exe'
		} else {
			Join-Path $BuildDir 'tests' 'firebird_odbc_tests'
		}

		if ($Sanitizer -eq 'Valgrind' -and -not $IsWindowsOS) {
			# Run the test executable once under Valgrind. CTest would start a new
			# Valgrind process for each test, which is far slower.
			$valgrindArgs = @(
				'--leak-check=full'
				'--show-leak-kinds=definite'
				'--errors-for-leak-kinds=definite'
				'--num-callers=25'
				'--error-exitcode=1'
				"--suppressions=$(Join-Path $BuildRoot 'valgrind.supp')"
			)
			$filter = if ($cfg.Filter) { $cfg.Filter } else { '*' }
			print Cyan "    Valgrind, filter: $filter"
			# Some tests look for the driver relative to the working directory.
			Push-Location (Join-Path $BuildDir 'tests')
			try {
				exec { valgrind @valgrindArgs $testExe "--gtest_filter=$filter" }
			} finally {
				Pop-Location
			}
		} elseif ($cfg.Filter) {
			# Run only charset-sensitive suites for non-default configurations
			print Cyan "    Filter: $($cfg.Filter)"
			exec { & $testExe --gtest_filter=$($cfg.Filter) }
		} else {
			# Run full suite for the primary (UTF8) configuration
			exec { ctest --test-dir $BuildDir -C $Configuration --output-on-failure }
		}
		$passed++
	}

	print Green "All $passed test runs passed."
}

# Synopsis: Register the ODBC driver on the system.
task install build, {
	if ($IsWindowsOS) {
		Install-WindowsDriver
	} elseif ($IsLinuxOS) {
		Install-LinuxDriver
	} else {
		throw 'Unsupported OS. Only Windows and Linux are supported.'
	}
}

# Synopsis: Unregister the ODBC driver from the system.
task uninstall {
	if ($IsWindowsOS) {
		Uninstall-WindowsDriver
	} elseif ($IsLinuxOS) {
		Uninstall-LinuxDriver
	} else {
		throw 'Unsupported OS. Only Windows and Linux are supported.'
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
	Set-ItemProperty -Path $regPath -Name 'DriverODBCVer' -Value '03.51' -Type String -Force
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