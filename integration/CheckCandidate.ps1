param([Parameter(Mandatory=$true)][string]$Repository,[Parameter(Mandatory=$true)][string]$DxSdk,[switch]$Stable16)
$ErrorActionPreference='Stop'
$rev=if($Stable16){'64cb8b3af1faccc33c470be024b9221f5ea2e5a5'}else{'dbd06997a90738adfbfc035be1cc88a012e17fce'}
$id=$rev.Substring(0,8)
$dest="$PSScriptRoot\build\final-export-$id"
if(!(Test-Path "$DxSdk\Include\d3dx9.h")){throw "Supply a legacy DXSDK path."}
if(!(Test-Path $dest)) {
    New-Item -ItemType Directory -Path $dest -Force|Out-Null
    git -C $Repository -c core.autocrlf=false archive --format=tar --output="$dest\source.tar" $rev Client Shared vendor
    if($LASTEXITCODE){throw 'Git export failed.'}
    tar.exe --exclude=vendor/ehs/ehs -xf "$dest\source.tar" -C $dest
    if($LASTEXITCODE){throw 'Source extraction failed.'}
}
$vs=& "$([Environment]::GetFolderPath('ProgramFilesX86'))\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if(!$env:VSCMD_VER){ & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch x86 -HostArch amd64 -SkipAutomaticLocation |Out-Null }
if($env:VSCMD_ARG_TGT_ARCH -ne 'x86'){throw 'Use a fresh x86 build shell.'}
Push-Location $dest
try {
    $patch="$PSScriptRoot\proposal\$id.patch"
    if(!(Test-Path 'Client\mods\deathmatch\logic\StreamSession.h')){
        foreach($entry in Select-String -Path $patch -Pattern '^--- a/(.+)$'){
            $file=$entry.Matches[0].Groups[1].Value
            $target=Join-Path $dest $file
            $text=[IO.File]::ReadAllText($target).Replace([string][char]13+[char]10,[string][char]10)
            [IO.File]::WriteAllText($target,$text,[Text.UTF8Encoding]::new($false))
            $blob=git -C $Repository rev-parse ($rev+':'+$file)
            if((git hash-object --no-filters $target) -ne $blob){throw "Patch base differs from Git object $file"}
        }
        git -c core.autocrlf=false apply --whitespace=error --check $patch
        if($LASTEXITCODE){throw 'Pinned patch failed check.'}
        git -c core.autocrlf=false apply --whitespace=error $patch
        if($LASTEXITCODE){throw 'Patch failed.'}
    }
    git -c core.autocrlf=false apply --reverse --check $patch
    if($LASTEXITCODE){throw 'Snapshot mismatch.'}
    $options=@('/nologo','/c','/W3','/O2','/MT','/EHsc','/Zc:__cplusplus','/fp:precise',"/I$DxSdk\Include")
    $options+=('vendor include vendor/sparsehash/src/windows Shared/sdk Client/mods/deathmatch Client/mods/deathmatch/logic Client/sdk Client vendor/pthreads/include vendor/bochs vendor/bass vendor/libspeex vendor/zlib vendor/pcre vendor/pcre2 vendor/json-c vendor/lua/src Shared/mods/deathmatch/logic Shared/animation Shared vendor/sparsehash/src vendor/lunasvg/include'.Split(' ')|ForEach-Object{"/I$_"})
    $options+=('_CRT_SECURE_NO_WARNINGS _SCL_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE NOMINMAX _TIMESPEC_DEFINED MTA_RELEASE WIN32 _WIN32 _WIN32_WINNT=0x601 _MSC_PLATFORM_TOOLSET=143 LUNASVG_BUILD LUA_USE_APICHECK SDK_WITH_BCRYPT _WINDLL _MBCS'.Split(' ')|ForEach-Object{"/D$_"})
    if($Stable16){$options+='/std:c++17'}else{
        $options+=@('/std:c++latest','/permissive-')
        $options+=('CBikeHandlingEntry CBoatHandlingEntry CFlyingHandlingEntry CHandlingEntry CVehicleAudioSettingsEntry'.Split(' ')|ForEach-Object{"/FIgame/$_.h"})
    }
    $log="$PSScriptRoot\results\compile-$id.log"
    & cl.exe @options /MP2 Client\mods\deathmatch\logic\CClientManager.cpp Client\mods\deathmatch\logic\CClientStreamer.cpp >$log 2>&1
    if($LASTEXITCODE){Select-String -Path $log 'error ' |Select-Object -First 4|ForEach-Object Line;throw 'Owner compilation failed.'}
    Get-Item CClientManager.obj,CClientStreamer.obj|Select-Object Name,Length
} finally {Pop-Location}


