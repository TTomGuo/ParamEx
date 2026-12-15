param([Parameter(Mandatory)][string]$Executable)
$ErrorActionPreference = 'Stop'
$version = & "$PSScriptRoot\..\build\release-version.ps1" -Executable $Executable
if ($version -cne '2.4.0') { throw "Unexpected release version $version" }

foreach ($flag in '--version','-V') {
    $start = [Diagnostics.ProcessStartInfo]::new((Resolve-Path -LiteralPath $Executable).Path, $flag)
    $start.UseShellExecute = $false
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $process = [Diagnostics.Process]::Start($start)
    try {
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while (!$process.WaitForExit(10)) {
            $process.Refresh()
            $handle = $process.MainWindowHandle
            if ($null -eq $handle) {
                $process.Refresh()
                if ($process.HasExited) { break }
                throw "$flag MainWindowHandle unreadable while process is running"
            } elseif ($handle -ne [IntPtr]::Zero) {
                throw "$flag opened a window"
            }
            if ($timer.ElapsedMilliseconds -gt 5000) { throw "$flag timed out" }
        }
        $process.WaitForExit()
        $stdout = $process.StandardOutput.ReadToEnd()
        $stderr = $process.StandardError.ReadToEnd()
        if ($process.ExitCode -ne 0 -or $stdout -cne "ParamEx $version`r`n" -or $stderr) {
            throw "$flag exited $($process.ExitCode) with stdout '$stdout' and stderr '$stderr'"
        }
        Write-Host "PASS $flag printed ParamEx $version and exited 0 without a window"
    } finally {
        if (!$process.HasExited) { $process.Kill() }
        $process.Dispose()
    }
}
