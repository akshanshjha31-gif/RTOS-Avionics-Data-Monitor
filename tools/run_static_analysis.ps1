# Static analysis of project sources (vendor code excluded).
# Usage (from the repository root):
#   powershell -ExecutionPolicy Bypass -File tools/run_static_analysis.ps1
$ErrorActionPreference = 'Stop'
$cppArgs = @(
    '--enable=warning,style,performance,portability', '--std=c11',
    '--inline-suppr', '--error-exitcode=1',
    '--suppress=missingIncludeSystem', '--suppress=unusedFunction', '--suppress=unmatchedSuppression',
    '-DSTM32F103xB', '-DUSE_HAL_DRIVER', '-DCFG_ENABLE_FAULT_INJECTION=1', '-DCFG_ENABLE_IWDG=1',
    '-Ifirmware/Core', '-Ifirmware/Core/Config', '-Ifirmware/Drivers', '-Ifirmware/Application',
    '-Ifirmware/Protocol', '-Ifirmware/Monitoring', '-Ifirmware/Diagnostics',
    '-q', 'firmware/'
)
& cppcheck @cppArgs
if ($LASTEXITCODE -ne 0) { Write-Error "cppcheck reported findings"; exit 1 }
Write-Host 'cppcheck: no findings'
