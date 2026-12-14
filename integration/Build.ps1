param([switch]$Baseline,[switch]$Release,[switch]$Stable16,[switch]$Observe)
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
$vs=& "$([Environment]::GetFolderPath('ProgramFilesX86'))\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$ms="$vs\MSBuild\Current\Bin\amd64\MSBuild.exe"
$mode=if($Release){'Release'}else{'Debug'}
$test=if($Release){'Tests_Client.exe'}else{'Tests_Client_d.exe'}
$label=if($Baseline){"upstream-$mode"}else{"bridge-$mode"}
if($Baseline -and ($Stable16 -or $Observe)){throw 'Baseline has no added tests.'}
if($Stable16){$label+='-16'}
if($Observe){$label+='-observed'}
New-Item -ItemType Directory -Force "bin\$label","results","build" |Out-Null
if(!$Baseline) {
    & .\Extract.ps1 -Stable16:$Stable16 -Observe:$Observe
    $hash=(Get-FileHash 'frozen\CStreamOrder.h').Hash
    if($hash -ne '0B69D1D014BC38AF81245DD2063692C3C37251ED914BA70825557A6A9DB423CB'){throw "Frozen Native Core hash mismatch"}
    if(!$env:VSCMD_VER){ & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch x86 -HostArch amd64 -SkipAutomaticLocation |Out-Null }
    if($env:VSCMD_ARG_TGT_ARCH -ne "x86"){throw "Use a fresh x86 build shell."}
    & cl.exe /nologo /MT /EHsc /std:c++17 /DNOMINMAX /O2 /W4 /utf-8 src\CoreHost.cpp /Fo"build\CoreHost.obj" /Fe"bin\$label\NativeCoreHost.exe" > "results\host-$mode.log" 2>&1
    if($LASTEXITCODE){Get-Content "results\host-$mode.log" -Tail 10;throw "Core host failed"}
}
$env:_CL_='/MP4'
& $ms 'upstream\Build\Tests_Client.vcxproj' "/p:Configuration=$mode" /p:Platform=Win32 /p:PlatformToolset=v143 "/p:SolutionDir=$PSScriptRoot\upstream\Build\" "/p:TestBridge=$(!$Baseline)" "/p:ForceImportBeforeCppTargets=$PSScriptRoot\Bridge.targets" /m:2 /nologo /v:minimal /nr:false >"results\$label-build.log" 2>&1
if($LASTEXITCODE){Select-String -Path "results\$label-build.log" -Pattern "error " |Select-Object -First 5|ForEach-Object{$_.Line};throw 'Test host failed'}
Copy-Item -LiteralPath "upstream\Bin\tests\$test" -Destination "bin\$label\$test"
& "bin\$label\$test" "--gtest_output=xml:results\$label.xml" --gtest_color=no >"results\$label.log" 2>&1
$rc=$LASTEXITCODE
Get-Content "results\$label.log" -Tail 8
if($rc){throw 'Test run failed'}
if(!$Baseline -and !(Select-String -Path "results\$label.log" -SimpleMatch 'HyperionBridge.')){throw 'No bridge tests were registered.'}


