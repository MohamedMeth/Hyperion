[CmdletBinding()]
param(
    [ValidateNotNullOrEmpty()][string] $Upstream = (Join-Path $PSScriptRoot '../.upstream/mtasa-blue')
)
$ErrorActionPreference = 'Stop'
$expected = '5bfe9d7746529cbd8db6b895d8cf7c946159be38'
$headRevision = & git -C $Upstream rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $headRevision -ne $expected) {
    throw "The benchmark requires MTA v1.6.0 at $expected."
}

$project = Split-Path -Parent $PSScriptRoot
$output = Join-Path $project 'build'
$zlib = Join-Path $Upstream 'vendor/zlib'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$crcObject = Join-Path $output 'mta-zlib-crc32.o'
$binary = Join-Path $output 'checksum_benchmark.exe'
& gcc -std=c17 -O3 -DNDEBUG -c (Join-Path $zlib 'crc32.c') -o $crcObject
if ($LASTEXITCODE -ne 0) { throw 'zlib CRC compilation failed.' }

& g++ -std=c++20 -O3 -DNDEBUG -Wall -Wextra -Wpedantic -Werror -pthread `
    -I (Join-Path $project 'native/include') -I $zlib `
    (Join-Path $project 'native/src/scheduler.cpp') `
    (Join-Path $PSScriptRoot 'checksum_benchmark.cpp') $crcObject -lbcrypt -o $binary
if ($LASTEXITCODE -ne 0) { throw 'Checksum benchmark compilation failed.' }
Write-Output $binary
