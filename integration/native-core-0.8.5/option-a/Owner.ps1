param([Parameter(Mandatory)][string]$Tree,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$logic=Join-Path (Resolve-Path $Tree) "Client\mods\deathmatch\logic"
$body=Get-Content "$logic\CClientColManager.cpp" -Raw
$source=foreach($method in 'GetReviewedProvider','GetPolygonMode','DoHitDetectionForColShape'){
    $pattern="(?ms)^[^\r\n]*CClientColManager::$method\([^\r\n]*\)\r?\n\{.*?^\}"
    $m=[regex]::Matches($body,$pattern)
    if($m.Count -ne 1){throw "Owner method changed, review required for $method"}
    $m[0].Value
}
Push-Location $Output
try{
    $source | Set-Content owner.inc -Encoding ascii
    $flags=@('/nologo','/O2','/W4','/WX','/std:c++17','/EHsc','/MT','/DNOMINMAX',"/I$logic",'/I.')
    foreach($variant in 'Stock','OptIn'){
        $opts=if($variant -eq 'Stock'){@()}else{@('/DMTA_WITH_POLYGON_PROVIDER_V1','HyperionPolygon.lib')}
        & cl.exe @flags "$PSScriptRoot\tests\Owner.cpp" @opts "/FeOwner$variant.exe"
        if($LASTEXITCODE){throw "$variant build failed"}
        & ".\Owner$variant.exe"
        if($LASTEXITCODE){throw "$variant contract failed"}
    }
}finally{Pop-Location}
