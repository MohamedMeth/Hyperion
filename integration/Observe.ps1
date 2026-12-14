$ErrorActionPreference='Stop'
$path=Join-Path $PSScriptRoot 'frozen\CStreamOrder.h'
if ((Get-FileHash -LiteralPath $path).Hash -ne '0B69D1D014BC38AF81245DD2063692C3C37251ED914BA70825557A6A9DB423CB') { throw 'Unexpected frozen source' }
$text=[IO.File]::ReadAllText($path)
$text=$text.Replace('std::sort(job.keys.begin(), job.keys.end());','Observe::Sort(true, job.sample.id, job.keys.begin(), job.keys.end());')
$text=$text.Replace('std::sort(keys.begin() + split, keys.end());','Observe::Sort(false, job.sample.id, keys.begin() + split, keys.end());')
if ([regex]::Matches($text,'Observe::Sort').Count -ne 2) { throw 'Expected exactly two measured calls.' }
New-Item -ItemType Directory -Force (Join-Path $PSScriptRoot 'build')|Out-Null
@('#include "../src/Observe.h"',$text)|Set-Content (Join-Path $PSScriptRoot 'build\ObservedOrder.h') -Encoding utf8NoBOM
