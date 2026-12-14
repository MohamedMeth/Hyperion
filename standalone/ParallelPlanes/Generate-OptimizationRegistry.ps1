param([Parameter(Mandatory)][string]$Registry,[Parameter(Mandatory)][string]$Header)
$ErrorActionPreference='Stop'
$catalog=Get-Content -LiteralPath $Registry -Raw -Encoding utf8 | ConvertFrom-Json
$entries=@($catalog.Optimizations)
if ($catalog.Version -ne 1 -or $catalog.EngineFingerprint -cnotmatch '^[A-F0-9]{64}$' -or
    @($catalog.Categories).Count -ne 12 -or @($entries.Id | Sort-Object -Unique).Count -ne $entries.Count) {
    throw 'Invalid optimization registry metadata.'
}
$bits=0
$native=@($entries | Where-Object Bit)
foreach($item in $native) {
    $values=if($item.Choices){$item.Choices.Count-1}else{1}
    $first=[int]$item.Bit
    $field=$first*$values
    if($first -le 0 -or ($first -band ($first-1)) -or $field -gt 1023 -or ($bits -band $field)){throw "Invalid bit field $($item.Id)"}
    $bits=$bits -bor $field
}
$allowed=@()
for($mask=0;$mask -le $bits;$mask++){
    $enabled=@($native | Where-Object {
        $field=[int]$_.Bit
        if($_.Choices){$field *= $_.Choices.Count-1}
        ($mask -band $field) -ne 0
    })
    $valid=$mask -gt 0 -and ($mask -band (-bnot $bits)) -eq 0
    foreach($item in $enabled){
        foreach($needed in @($item.Dependencies)){if($needed -notin $enabled.Id){$valid=$false}}
        foreach($conflict in @($item.Conflicts)){if($conflict -in $enabled.Id){$valid=$false}}
    }
    $allowed+=([string]$valid).ToLowerInvariant()
}
$lines=@('#pragma once','#include <array>','#include <string_view>','namespace hyperion::gta::registry {',
    ('inline constexpr std::wstring_view engine_fingerprint = L"{0}";' -f $catalog.EngineFingerprint),
    ('inline constexpr std::array<bool, {0}> allowed_masks{{{1}}};' -f $allowed.Count,($allowed -join ', ')))
foreach($item in $native){
    if($item.Id -cnotmatch '^[a-z][a-z_]+$'){throw 'Invalid C++ identifier'}
    $lines+=('inline constexpr unsigned {0}_bit = {1};' -f $item.Id,$item.Bit)
}
foreach($field in @($entries.Parameters | Where-Object { $_.Id })){
    if($field.Id -cnotmatch '^[a-z][a-zA-Z]+$' -or $field.Min -gt $field.Default -or $field.Max -lt $field.Default){
        throw 'Invalid configuration schema.'
    }
    $lines+=('inline constexpr int {0}_min = {1};' -f $field.Id,$field.Min)
    $lines+=('inline constexpr int {0}_max = {1};' -f $field.Id,$field.Max)
    $lines+=('inline constexpr int {0}_default = {1};' -f $field.Id,$field.Default)
}
$lines+='}'
$lines | Set-Content -LiteralPath $Header -Encoding ascii

