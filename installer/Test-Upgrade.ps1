# Installs an old release, installs a new one over it, and checks that nothing of the old one is left.
# It changes the ODBC drivers of this computer: only for CI and virtual machines.
param(
	[Parameter(Mandatory)][string]$OldMsi,
	[Parameter(Mandatory)][string]$NewMsi,
	# Folder below the Windows folder = the DLL that must be there after the upgrade
	[Parameter(Mandatory)][hashtable]$Dlls
)
$ErrorActionPreference = 'Stop'
$driverName = 'Firebird ODBC Driver'

function Invoke-Msi([string]$Action, [string]$Msi) {
	$log = Join-Path ([IO.Path]::GetTempPath()) 'upgrade.log'
	$proc = Start-Process msiexec.exe -ArgumentList "$Action `"$Msi`" /qn /norestart /l*v `"$log`"" -Wait -PassThru
	if ($proc.ExitCode -ne 0) {
		Get-Content $log -Tail 50
		throw "msiexec $Action $Msi failed with exit code $($proc.ExitCode)"
	}
}

function Get-Installed {
	@(Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
		'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*' -ErrorAction SilentlyContinue |
		Where-Object { $_.PSObject.Properties['DisplayName'] -and $_.DisplayName -eq $driverName })
}

function Get-DllPath([string]$Folder) { Join-Path $env:SystemRoot $Folder 'FirebirdODBC.dll' }

# The setting for connection pools, for each kind of driver that the package has
$driverKeys = foreach ($folder in $Dlls.Keys) {
	$software = if ($folder -eq 'SysWOW64') { 'SOFTWARE\WOW6432Node' } else { 'SOFTWARE' }
	"HKLM:\$software\ODBC\ODBCINST.INI\$driverName"
}
function Get-PoolTimeout([string]$Key) { (Get-ItemProperty $Key -ErrorAction SilentlyContinue).PSObject.Properties['CPTimeout'].Value }

$errors = @()
if (Get-Installed) { throw "'$driverName' is already installed" }

Invoke-Msi '/i' $OldMsi
foreach ($folder in $Dlls.Keys) {
	$path = Get-DllPath $folder
	Write-Host "Old: $path $((Get-Item $path).VersionInfo.FileVersionRaw)"
	if ((Get-FileHash $path).Hash -eq (Get-FileHash $Dlls[$folder]).Hash) { throw 'The old and the new DLL are the same' }
}

# Somebody has turned on connection pools
$timeout = 77
foreach ($key in $driverKeys) { Set-ItemProperty $key -Name CPTimeout -Value "$(($timeout++))" -Type String }

Invoke-Msi '/i' $NewMsi
$timeout = 77
foreach ($key in $driverKeys) {
	$value = Get-PoolTimeout $key
	if ($value -ne "$timeout") { $errors += "CPTimeout in $key is '$value' and not $timeout after the upgrade" }
	++$timeout
}
foreach ($folder in $Dlls.Keys) {
	$path = Get-DllPath $folder
	if (!(Test-Path $path)) {
		$errors += "$path is missing after the upgrade"
	} elseif ((Get-FileHash $path).Hash -ne (Get-FileHash $Dlls[$folder]).Hash) {
		$errors += "$path is not the new one"
	} else {
		Write-Host "New: $path $((Get-Item $path).VersionInfo.FileVersionRaw)"
	}
}
$installed = Get-Installed
if ($installed.Count -ne 1) { $errors += "'$driverName' is installed $($installed.Count) times" }
if (!(Get-OdbcDriver -Name $driverName -ErrorAction SilentlyContinue)) { $errors += 'The driver is not registered' }

Invoke-Msi '/x' $NewMsi
foreach ($folder in $Dlls.Keys) {
	if (Test-Path (Get-DllPath $folder)) { $errors += "$(Get-DllPath $folder) is left after uninstalling" }
}
foreach ($key in $driverKeys) { if (Test-Path $key) { $errors += "$key is left after uninstalling" } }
if (Get-Installed) { $errors += "'$driverName' is still installed after uninstalling" }

if ($errors) { throw "The upgrade failed:`n$($errors -join "`n")" }
Write-Host 'PASS: The new release has replaced the old one'
