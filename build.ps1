param(
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $OutDir) {
    $OutDir = Join-Path $repoRoot "dist"
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$src = Join-Path $repoRoot "src\RapooBattery.c"
$out = Join-Path $OutDir "RapooBattery.dll"

function Find-X64Gcc {
    $candidates = @(
        "x86_64-w64-mingw32-gcc",
        "C:\msys64\mingw64\bin\gcc.exe",
        "C:\msys64\ucrt64\bin\gcc.exe",
        "C:\msys64\usr\bin\gcc.exe"
    )
    foreach ($c in $candidates) {
        $cmd = Get-Command $c -ErrorAction SilentlyContinue
        if ($cmd) {
            $machine = & $cmd.Source -dumpmachine 2>$null
            if ($machine -like "x86_64-*") {
                return $cmd.Source
            }
        }
    }
    return $null
}

$gcc = Find-X64Gcc
if ($gcc) {
    $gccDir = Split-Path -Parent $gcc
    $env:PATH = "$gccDir;$env:PATH"
    Write-Host "Using GCC: $gcc ($(& $gcc -dumpmachine))"

    & $gcc `
        -std=c11 -O2 -s -Wall -Wextra -fno-builtin -finput-charset=UTF-8 `
        -DRAPOO_NO_CRT -shared -nostdlib `
        -I (Join-Path $repoRoot "src") $src `
        "-Wl,--entry,DllMain" "-Wl,--enable-stdcall-fixup" `
        -lkernel32 -luser32 -lhid -lsetupapi `
        -o $out

    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} else {
    $cl = Get-Command cl.exe -ErrorAction SilentlyContinue
    if (-not $cl) {
        throw "No x64 C compiler found. Install MinGW-w64 / MSYS2 GCC or run from an x64 Visual Studio Developer Prompt."
    }
    Write-Host "Using MSVC: $($cl.Source)"
    $obj = Join-Path $OutDir "RapooBattery.obj"
    & $cl.Source /nologo /O2 /W4 /utf-8 /LD /I (Join-Path $repoRoot "src") `
        "/Fo$obj" "/Fe$out" $src `
        /link kernel32.lib user32.lib hid.lib setupapi.lib
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Remove-Item -Force -ErrorAction SilentlyContinue $obj, (Join-Path $OutDir "RapooBattery.exp"), (Join-Path $OutDir "RapooBattery.lib")
}

$item = Get-Item $out
Write-Host "Built $($item.FullName) ($($item.Length) bytes)"
