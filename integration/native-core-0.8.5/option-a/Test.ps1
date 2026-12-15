param([Parameter(Mandatory)][string]$Tree,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$logic=Join-Path (Resolve-Path $Tree) "Client\mods\deathmatch\logic"
if(!(Test-Path "$logic\MtaPolygonProviderV1.h")){throw "Apply the matching MTA patches first"}
if(!(Get-Command cl.exe -ErrorAction SilentlyContinue)){throw "Run from an x86 Visual Studio developer PowerShell"}
New-Item -ItemType Directory $Output -Force|Out-Null
Push-Location $Output
try{
$flags=@('/nologo','/O2','/MT','/W4','/WX','/EHsc','/std:c++17','/DNOMINMAX',"/I$logic")
& cl.exe @flags /c "$PSScriptRoot\provider\HyperionPolygon.cpp" /FoHyperionPolygon.obj
if($LASTEXITCODE){throw "provider compile"}
& lib.exe /nologo /out:HyperionPolygon.lib HyperionPolygon.obj
if($LASTEXITCODE){throw "provider archive"}
& cl.exe @flags /c "$PSScriptRoot\tests\Contract.cpp" /FoContract.obj
if($LASTEXITCODE){throw "contract compile"}
& link.exe /nologo /out:StaticContract.exe Contract.obj HyperionPolygon.lib
if($LASTEXITCODE){throw "static link"}
& .\StaticContract.exe
if($LASTEXITCODE){throw "static contract"}
# An independent ordinary Windows test executable checks a separately linked binary.
# No game process or client module loads this test DLL.
& link.exe /nologo /dll /out:ContractProvider.dll /implib:ContractProvider.lib /export:MtaGetPolygonProviderV1 HyperionPolygon.obj
if($LASTEXITCODE){throw "test provider DLL"}
& link.exe /nologo /out:DllContract.exe Contract.obj ContractProvider.lib
if($LASTEXITCODE){throw "dynamic test link"}
& .\DllContract.exe
if($LASTEXITCODE){throw "independent contract"}
}finally{Pop-Location}
