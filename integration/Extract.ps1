param([switch]$Stable16,[switch]$Observe)
$ErrorActionPreference='Stop'
$source=Join-Path $PSScriptRoot 'upstream\Client\mods\deathmatch\logic\CClientStreamer.cpp'
$expected='8DADAD37F79C4C9DF03BDF70915D371141E36B6EC2D85F3D8E32EF35EC127200'
if($Stable16) {
    $source=Join-Path $PSScriptRoot 'refs\Streamer16.cpp'
    $expected='E9E531D6CC3B98B8BCE5E79AFD8A1C0DBFAB301B4C4EF557BAC77522A7CDCC0D'
}
if((Get-FileHash -LiteralPath $source).Hash -ne $expected) { throw 'Unexpected streamer source.' }
$raw=[IO.File]::ReadAllText($source)
function Get-StreamerFunction([string]$Name) {
    $m=[regex]::Matches($raw, '(?ms)^(?:void|bool) CClientStreamer::'+$Name+'\([^\r\n]*\)\r?\n\{.*?^\}\r?$')
    if ($m.Count -ne 1) { throw "Expected one definition for $Name." }
    $m[0].Value
}
$functions=foreach($name in 'SetExpDistances','CompareExpDistance','Restream'){Get-StreamerFunction $name}
New-Item -ItemType Directory -Force (Join-Path $PSScriptRoot 'build')|Out-Null
$functions|Set-Content (Join-Path $PSScriptRoot 'build\Restream.inc') -Encoding utf8NoBOM
$flags=@('// Generated diagnostic flags')
if($Stable16){
    $flags+='#define TEST_STABLE16'
    $original=Get-StreamerFunction 'OnEnterSector'
    $edit=$original.Replace('::OnEnterSector(','::CandidateSector(').Replace('m_ActiveElements.sort(CompareExpDistance);','m_pOrder->Sort(m_ActiveElements, CompareExpDistance);')
    if(!$edit.Contains('m_pOrder->Sort')){throw 'Expected sector boundary.'}
    @($original,$edit)|Set-Content (Join-Path $PSScriptRoot 'build\Sector.inc') -Encoding utf8NoBOM
}
if($Observe){ & "$PSScriptRoot\Observe.ps1"; $flags+='#define TEST_OBSERVE' }
$flags|Set-Content (Join-Path $PSScriptRoot 'build\Options.inc') -Encoding utf8NoBOM
