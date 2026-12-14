#requires -Version 7.0
[CmdletBinding()]
param([string]$Wix='wix')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$version=([xml](Get-Content -LiteralPath "$root\Hyperion.Desktop\Hyperion.Desktop.csproj" -Raw)).Project.PropertyGroup.Version
$artifact="Hyperion-$version-win-x64.msi"
$out=Join-Path $root 'downloads'
$temp=Join-Path $root ('build\msi-'+[guid]::NewGuid().ToString('N'))
$payload=Join-Path $temp 'app'
New-Item -ItemType Directory -Force -Path $out,$payload|Out-Null
$pm=Join-Path $PSScriptRoot 'PresentMon-2.6.1-x64.exe'
if((Get-FileHash $pm -Algorithm SHA256).Hash -ne '809C339627136CB618B1C702A330045614D90BED42A9A4C74F0D817D8142845A'){throw 'PresentMon checksum mismatch.'}
& dotnet publish "$root\Hyperion.Desktop" -c Release --self-contained false -p:DebugType=None -p:PlatformTarget=x64 -o $payload
if($LASTEXITCODE){throw 'Desktop publish failed.'}
Copy-Item -LiteralPath $pm,"$PSScriptRoot\PresentMon-LICENSE.txt","$root\docs\USER-GUIDE.md" -Destination $payload
Copy-Item -LiteralPath "$root\LICENSE" -Destination "$payload\LICENSE.txt"
Push-Location $temp
try {
    & $Wix build "$PSScriptRoot\Hyperion.wxs" -arch x64 -d "Version=$version" -d "Payload=$payload" -o "$temp\$artifact"
    if($LASTEXITCODE){throw 'WiX build failed.'}
    & $Wix msi decompile "$temp\$artifact" -x "$temp\extracted" -o "$temp\layout.wxs"
    if($LASTEXITCODE){throw 'MSI payload extraction failed.'}
    $expected=@(Get-ChildItem -File $payload |ForEach-Object {(Get-FileHash -LiteralPath $_.FullName).Hash}|Sort-Object)
    $expanded=@(Get-ChildItem -File -Recurse "$temp\extracted"|ForEach-Object {(Get-FileHash -LiteralPath $_.FullName).Hash})
    if($expected.Count -ne 9 -or @($expected|Where-Object {$_ -notin $expanded}).Count){throw 'MSI payload check failed.'}
    Copy-Item -LiteralPath "$temp\$artifact" -Destination $out -Force
    $sum=(Get-FileHash "$out\$artifact").Hash.ToLowerInvariant()
    "$sum  $artifact" | Set-Content -LiteralPath "$out\$artifact.sha256" -Encoding ascii
    Write-Output "Verified $($expected.Count) payloads in $out\$artifact"
    Write-Output $sum
} finally {Pop-Location}
