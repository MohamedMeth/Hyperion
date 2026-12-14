param([string]$Label='bridge-Release-16')
$ErrorActionPreference='Stop'
$exe=(Resolve-Path "$PSScriptRoot\bin\$Label\Tests_Client.exe").Path
$psi=[System.Diagnostics.ProcessStartInfo]::new($exe)
$psi.UseShellExecute=$false
$psi.CreateNoWindow=$true
$psi.RedirectStandardOutput=$true
$psi.Arguments='--gtest_also_run_disabled_tests --gtest_filter=HyperionRestream.DISABLED_InheritedPolicyToConsumer --gtest_color=no'
$psi.Environment['HYPERION_STREAM_SESSION']='v1.2'
$p=[System.Diagnostics.Process]::Start($psi)
$output=$p.StandardOutput.ReadToEnd()
$p.WaitForExit()
$output | Tee-Object -FilePath "$PSScriptRoot\results\session-$Label.log"
if($p.ExitCode -or $output -notmatch 'session version=1 policy=2 calls=1'){throw 'Missing or rejected session receipt.'}
