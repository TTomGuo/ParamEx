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
        & uv run --no-project --with ziglang==0.14.1 python -m ziglang clang -target x86_64-pc-windows-msvc `
            -std=c++20 -Wall -Wextra -Werror -Wshadow -fsyntax-only -I. -Isrc -Itests -DUNICODE -D_UNICODE `
            -DNOMINMAX -DWIN32_LEAN_AND_MEAN -DNDEBUG -D_USE_STD_VECTOR_ALGORITHMS=0 @sources
        if ($LASTEXITCODE) { throw 'Clang syntax check failed' }
        Write-Host "PASS Clang 19 ($($sources.Count) translation units)"
    } finally { Pop-Location }
}
