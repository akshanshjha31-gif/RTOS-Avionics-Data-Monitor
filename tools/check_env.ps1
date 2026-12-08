<#
  check_env.ps1 - Stage 1 environment inspection for rtos-avionics-data-monitor

  READ-ONLY: this script only queries tool versions, install locations and
  attached USB devices. It installs, modifies and flashes nothing.

  Usage (from a PowerShell prompt in the folder containing this script):
      powershell -ExecutionPolicy Bypass -File .\check_env.ps1

  Output: env_report.txt in the same folder. Review it (PATH entries may
  contain your user name) and share it.
#>

$ErrorActionPreference = 'Continue'
$Report = Join-Path $PSScriptRoot 'env_report.txt'
$Lines  = New-Object System.Collections.Generic.List[string]

function Add-Line([string]$Text) { $Lines.Add($Text); Write-Host $Text }
function Add-Section([string]$Title) { Add-Line ''; Add-Line "===== $Title =====" }

# Runs "<exe> <args>" if the exe is on PATH and records its location + output.
function Probe {
    param(
        [string]   $Exe,
        [string[]] $ToolArgs = @('--version'),
        [int]      $MaxLines = 3,
        [switch]   $PresenceOnly
    )
    $cmd = Get-Command $Exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $cmd) { Add-Line "[$Exe] NOT FOUND on PATH"; return }
    Add-Line "[$Exe] $($cmd.Source)"
    if ($PresenceOnly) { return }
    try {
        $out = & $cmd.Source @ToolArgs 2>&1 | ForEach-Object { "$_" }
        if ($MaxLines -gt 0) { $out = $out | Select-Object -First $MaxLines }
        foreach ($l in $out) { Add-Line "    $l" }
    } catch {
        Add-Line "    (failed to run: $($_.Exception.Message))"
    }
}

# ---------------------------------------------------------------- system
Add-Section 'System'
Add-Line "Date:        $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
Add-Line "OS:          $((Get-CimInstance Win32_OperatingSystem).Caption) $((Get-CimInstance Win32_OperatingSystem).Version)"
Add-Line "Arch:        $env:PROCESSOR_ARCHITECTURE"
Add-Line "PowerShell:  $($PSVersionTable.PSVersion)"

# ---------------------------------------------------------------- firmware toolchain
Add-Section 'Firmware toolchain (PATH)'
Probe 'arm-none-eabi-gcc'
Probe 'arm-none-eabi-gdb'
Probe 'arm-none-eabi-objcopy' -MaxLines 1
Probe 'cmake' -MaxLines 1
Probe 'ninja' -MaxLines 1
Probe 'make' -MaxLines 1
Probe 'mingw32-make' -MaxLines 1

Add-Section 'Debug / flash tools (PATH)'
Probe 'openocd' -MaxLines 2
Probe 'STM32_Programmer_CLI' -ToolArgs @('--version') -MaxLines 4
Probe 'ST-LINK_gdbserver' -PresenceOnly
Probe 'st-flash' -ToolArgs @('--version') -MaxLines 1
Probe 'pyocd' -ToolArgs @('--version') -MaxLines 1

# ---------------------------------------------------------------- host tools
Add-Section 'Host tools (PATH)'
Probe 'git' -MaxLines 1
Probe 'python' -MaxLines 1
Probe 'py' -ToolArgs @('-0p') -MaxLines 10
Probe 'python' -ToolArgs @('-m', 'pytest', '--version') -MaxLines 2
Probe 'python' -ToolArgs @('-c', 'import serial; print("pyserial", serial.__version__)') -MaxLines 2
Probe 'cppcheck' -MaxLines 1
Probe 'clang-tidy' -MaxLines 2

Add-Section 'VS Code'
Probe 'code' -MaxLines 3
Probe 'code' -ToolArgs @('--list-extensions', '--show-versions') -MaxLines 0

# ---------------------------------------------------------------- installs not on PATH
Add-Section 'Toolchain installs found outside PATH (search of common folders)'
$SearchRoots = @(
    'C:\ST',
    "$env:ProgramFiles\STMicroelectronics",
    "${env:ProgramFiles(x86)}\STMicroelectronics",
    "$env:ProgramFiles\Arm GNU Toolchain arm-none-eabi",
    "${env:ProgramFiles(x86)}\Arm GNU Toolchain arm-none-eabi",
    "${env:ProgramFiles(x86)}\GNU Arm Embedded Toolchain",
    "$env:ProgramFiles\CMake",
    "$env:APPDATA\xPacks",
    "$env:USERPROFILE\scoop\apps",
    'C:\msys64',
    'C:\OpenOCD'
) | Where-Object { $_ -and (Test-Path $_) }

if (-not $SearchRoots) { Add-Line '(none of the common install folders exist)' }
foreach ($root in $SearchRoots) {
    Add-Line "Searching $root ..."
    Get-ChildItem -Path $root -Recurse -Depth 7 -File -ErrorAction SilentlyContinue `
        -Include 'arm-none-eabi-gcc.exe', 'arm-none-eabi-gdb.exe', 'openocd.exe',
                 'STM32_Programmer_CLI.exe', 'ST-LINK_gdbserver.exe', 'cmake.exe', 'ninja.exe',
                 'make.exe', 'STM32CubeIDE.exe', 'STM32CubeMX.exe' |
        ForEach-Object { Add-Line "    $($_.FullName)" }
}

# ---------------------------------------------------------------- hardware
Add-Section 'USB debug probes and serial adapters (currently plugged in)'
$devs = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object {
    $_.FriendlyName -match 'ST-?Link|STM32|CH340|CH341|CP210|FTDI|FT232|PL2303|USB Serial|USB-SERIAL|\(COM\d+\)'
}
if ($devs) {
    foreach ($d in $devs) { Add-Line ("    {0,-8} {1,-10} {2}  [{3}]" -f $d.Status, $d.Class, $d.FriendlyName, $d.InstanceId) }
} else {
    Add-Line '    (no matching devices found - plug in ST-Link and USB-TTL adapter, then re-run)'
}
Add-Line "Serial ports: $(([System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object) -join ', ')"

# ---------------------------------------------------------------- PATH
Add-Section 'PATH entries'
$env:Path -split ';' | Where-Object { $_ } | ForEach-Object { Add-Line "    $_" }

$Lines | Set-Content -Path $Report -Encoding UTF8
Write-Host ''
Write-Host "Report written to $Report"
