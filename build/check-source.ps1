param([switch]$Clang)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$src = Join-Path $root 'src'
$tests = Join-Path $root 'tests'

# Tables consume physics results. The other I/O units have no dependency on the solver.
$imports = @{
    core = @()
    io = @('core')
    physics = @('core','io')
    tables = @('physics','io')
    platform = @('core')
    ui = @('core','io','tables','platform')
    app = @('core','platform','ui')
    tests = @('app','core','io','tables','physics','platform','ui')
}
$units = @{}
$files = Get-ChildItem -LiteralPath $src,$tests -File -Recurse |
    Where-Object { $_.Extension -in '.cpp','.h','.py','.ps1' }
foreach ($file in $files) {
    $path = $file.FullName
    $text = [IO.File]::ReadAllText($path)
    $test = $path.StartsWith("$tests\")
    if ($text.Contains("`r`n")) { throw "$path contains CRLF" }
    if ($text -match '(?m)[ \t]+$') { throw "$path contains trailing whitespace" }
    if (!$test -and $text -cmatch '\b(TODO|FIXME|HACK|XXX)\b') { throw "$path contains $($Matches[0])" }
    if ($file.Extension -notin '.cpp','.h') { continue }
    $layer = if ($test) { 'tests' } elseif ($path -like "$src\io\tables.*") { 'tables' }
             else { $file.Directory.Name }
    if (!$imports.ContainsKey($layer)) { throw "Unknown source layer for $path" }
    $units[$path] = $layer
}
foreach ($path in $units.Keys) {
    $from = $units[$path]
    foreach ($match in [regex]::Matches([IO.File]::ReadAllText($path), '(?m)^[ \t]*#\s*include\s*"([^"]+)"')) {
        $header = $match.Groups[1].Value
        $to = $units[[IO.Path]::GetFullPath("$(Split-Path $path)\$header")]
        if (!$to) { $to = $units[[IO.Path]::GetFullPath("$src\$header")] }
        if (!$to -or ($to -ne $from -and $to -notin $imports[$from])) {
            throw "Forbidden or unresolved include in $path -> $header"
        }
    }
}
Write-Host "PASS hygiene ($($files.Count) files) and layer dependencies ($($units.Count) C++ files)"
if ($Clang) {
    . "$PSScriptRoot\toolchain.ps1"
    Push-Location $root
    try {
        $cpp = @($units.Keys | Sort-Object | ForEach-Object { $_.Substring($root.Length + 1) })
        $sources = @($cpp -like '*.cpp')
        & uv run --no-project --with clang-format==19.1.7 clang-format --dry-run --Werror @cpp
        if ($LASTEXITCODE) { throw 'clang-format check failed' }
        Write-Host "PASS clang-format 19.1.7 ($($cpp.Count) files)"

        function Get-ClangVersion($exe, $prefix = @()) {
            $banner = (& $exe @prefix --version) -join ' '
            if (!$LASTEXITCODE -and $banner -match '\bclang version (\d+\.\d+\.\d+)') { [version]$Matches[1] }
        }
        $paths = @(
            if ($env:VCINSTALLDIR) { Join-Path $env:VCINSTALLDIR 'Tools\Llvm\x64\bin\clang.exe' }
            elseif ($env:VCToolsInstallDir) { Join-Path $env:VCToolsInstallDir '..\..\Llvm\x64\bin\clang.exe' }
            "$env:ProgramFiles\LLVM\bin\clang.exe"
            'clang.exe'
        )
        $version = $null
        $prefix = @()
        foreach ($candidate in Get-Command -Name $paths -CommandType Application -All -ErrorAction SilentlyContinue) {
            $found = Get-ClangVersion $candidate.Source
            if ($found.Major -ge 19 -and $found -gt $version) {
                $driver = $candidate.Source
                $version = $found
            }
        }
        if (!$version) {
            $driver = 'uv'
            $prefix = @('run','--no-project','--with','ziglang==0.14.1','python','-m','ziglang','clang')
            $version = Get-ClangVersion $driver $prefix
            if (!$version) { throw 'Cannot determine Zig Clang version' }
        }

        # Only relax the active STL's compiler floor for this syntax-only invocation.
        $stl = $env:INCLUDE.Split(';') | ForEach-Object {
            if ($_) { Get-Item -LiteralPath "$($_.Trim('"'))\yvals_core.h" -ErrorAction SilentlyContinue }
        } | Select-Object -First 1
        $guard = '(?m)^\s*#if\s+__clang_major__\s*<\s*(\d+)\s+_EMIT_STL_ERROR\(STL1000,'
        if ($stl -and [IO.File]::ReadAllText($stl.FullName) -match $guard -and
            $version.Major -lt [int]$Matches[1]) {
            Write-Warning "Clang $version is below the STL minimum ($($Matches[1])). Overriding STL1000 for this check."
            $prefix += '-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH'
        }
        & $driver @prefix -target x86_64-pc-windows-msvc `
            -std=c++20 -Wall -Wextra -Werror -Wshadow -fsyntax-only -I. -Isrc -Itests -DUNICODE -D_UNICODE `
            -DNOMINMAX -DWIN32_LEAN_AND_MEAN -DNDEBUG -D_USE_STD_VECTOR_ALGORITHMS=0 @sources
        if ($LASTEXITCODE) { throw 'Clang syntax check failed' }
        Write-Host "PASS Clang $version ($($sources.Count) translation units)"
    } finally { Pop-Location }
}
