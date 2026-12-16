<#
.SYNOPSIS
  Remove o SR2Fix da pasta do jogo. So apaga arquivos que sao do SR2Fix.
.PARAMETER All
  Tambem apaga sr2fix.log, sr2fix.prev.log e a pasta crashes (por padrao ficam para analise).
#>
param([string]$GamePath, [switch]$All)
. (Join-Path $PSScriptRoot 'common.ps1')

if (-not $GamePath) { $GamePath = Find-SR2GamePath }
Assert-GameNotRunning

$dll = Join-Path $GamePath 'dinput8.dll'
if (Test-Path -LiteralPath $dll) {
    if (Test-IsSR2FixFile $dll) { Remove-Item -LiteralPath $dll -Force; 'removido   dinput8.dll' }
    else { 'mantido    dinput8.dll (nao e do SR2Fix)' }
}
$ini = Join-Path $GamePath 'sr2fix.ini'
if (Test-Path -LiteralPath $ini) { Remove-Item -LiteralPath $ini -Force; 'removido   sr2fix.ini' }

$generated = @('sr2fix.log', 'sr2fix.prev.log', 'crashes')
foreach ($g in $generated) {
    $p = Join-Path $GamePath $g
    if (-not (Test-Path -LiteralPath $p)) { continue }
    if ($All) { Remove-Item -LiteralPath $p -Recurse -Force; "removido   $g" } else { "mantido    $g (use -All para apagar)" }
}
$m = Join-Path $SR2FixRoot 'install-manifest.json'
if (Test-Path -LiteralPath $m) { Remove-Item -LiteralPath $m -Force }
'SR2Fix desinstalado.'
