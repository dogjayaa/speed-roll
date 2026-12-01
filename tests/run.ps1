$ErrorActionPreference='Stop'
Push-Location (Split-Path $PSScriptRoot)
try {
    $out = 'build\tests'
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $libs = '-luser32','-lshell32','-lgdi32','-limm32','-ladvapi32','-lpsapi','-lcomctl32','-lole32','-luuid'
    foreach ($name in 'wheel','settings') {
        $exe = Join-Path $out "$name-tests.exe"
        & g++ -std=c++17 -O2 -Wall -Wextra -Wpedantic -static "tests/${name}_tests.cpp" -o $exe @libs
        if ($LASTEXITCODE) {throw "$name test build failed"}
        if ($name -eq 'wheel') {
            & $exe
            if ($LASTEXITCODE) {throw 'Wheel regression failed'}
        } else {
            foreach ($lang in 'zh','en') {
                foreach ($dpi in 96,144) {
                    & $exe $dpi (Join-Path $out "tuning-$lang-$dpi.bmp") (Join-Path $out "general-$lang-$dpi.bmp") $lang
                    if ($LASTEXITCODE) {throw "Settings regression failed: $lang / $dpi"}
                }
            }
        }
    }
} finally {Pop-Location}
