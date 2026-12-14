param([Parameter(Mandatory=$true)][string]$Repository,[string]$Base=$PSScriptRoot)
$ErrorActionPreference='Stop'
$sha='dbd06997a90738adfbfc035be1cc88a012e17fce'
$src=Join-Path $Base 'upstream'
New-Item -ItemType Directory -Path $src,"$Base\build","$Base\results" -Force | Out-Null
if(Get-ChildItem $src -Force){throw 'Supply an empty upstream folder.'}
git -C $Repository archive --format=tar --output="$Base\build\source.tar" $sha
if($LASTEXITCODE){throw 'Missing exact upstream revision.'}
tar.exe -xf "$Base\build\source.tar" -C $src
if($LASTEXITCODE){throw 'Source archive expansion failed.'}
Push-Location $src
try {
    & .\utils\premake5.exe vs2026 >"$Base\results\generate.log" 2>&1
    if($LASTEXITCODE){throw 'Project generation failed.'}
    if(!(Test-Path 'Build\Tests_Client.vcxproj')){throw 'No official test project generated.'}
    "Upstream snapshot $sha" | Tee-Object -FilePath "$Base\results\pin.txt"
} finally { Pop-Location }
