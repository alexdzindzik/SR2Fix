<#
.SYNOPSIS
  Instala o SR2Fix na pasta do jogo: copia dinput8.dll e (se ainda nao existir) sr2fix.ini.
  Nao altera nenhum arquivo original do jogo. Pode ser rodado varias vezes.
.PARAMETER Configuration
  Release (padrao) ou Debug.
.PARAMETER ResetConfig
  Sobrescreve o sr2fix.ini da pasta do jogo com o padrao do projeto.
.PARAMETER Language
  Idioma dos comentarios do ini copiado / language of the ini comments: pt-BR (padrao) ou en.
#>
param(
    [string]$GamePath,
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [switch]$ResetConfig,
    [ValidateSet('pt-BR', 'en')][string]$Language = 'pt-BR'
)
. (Join-Path $PSScriptRoot 'common.ps1')

if (-not $GamePath) { $GamePath = Find-SR2GamePath }
Assert-GameNotRunning

$dll = Join-Path $SR2FixRoot "build\$Configuration\dinput8.dll"
$iniName = if ($Language -eq 'en') { 'sr2fix.en.ini' } else { 'sr2fix.ini' }
$ini = Join-Path $SR2FixRoot "config\$iniName"
# No pacote do release a DLL pronta fica na raiz.
$packed = Join-Path $SR2FixRoot 'dinput8.dll'
if (Test-Path -LiteralPath $packed) { $dll = $packed }
if (-not (Test-Path -LiteralPath $dll)) { throw "Build nao encontrado: $dll. Rode: cmake --build --preset $($Configuration.ToLower())" }

$dstDll = Join-Path $GamePath 'dinput8.dll'
$dstIni = Join-Path $GamePath 'sr2fix.ini'
if ((Test-Path -LiteralPath $dstDll) -and -not (Test-IsSR2FixFile $dstDll)) {
    throw "Ja existe um dinput8.dll que NAO e do SR2Fix em $GamePath. Nada foi alterado. Remova-o ou mova-o antes."
}

Copy-Item -LiteralPath $dll -Destination $dstDll -Force
$iniAction = 'mantido (suas configuracoes)'
if ($ResetConfig -or -not (Test-Path -LiteralPath $dstIni)) {
    Copy-Item -LiteralPath $ini -Destination $dstIni -Force
    $iniAction = 'copiado do padrao'
}

# Fontes nitidas do HUD ([HUD] SharpFonts=1): refeitas das fontes do proprio jogo (so le os .vpp_pc). Sem Python
# o fix usa as fontes originais.
$fontsAction = 'nao geradas (Python nao encontrado; o jogo usa as fontes originais)'
if (Get-Command python -ErrorAction SilentlyContinue) {
    python -I (Join-Path $PSScriptRoot 'font_hd.py') $GamePath | Out-Null
    $n = @(Get-ChildItem (Join-Path $GamePath 'sr2fix_files\fonts_hd') -Filter *.sr2font -ErrorAction SilentlyContinue).Count
    $fontsAction = if ($n) { "$n arquivos em sr2fix_files\fonts_hd" } else { 'falhou ao gerar (o jogo usa as fontes originais)' }
}

# Tabelas de distancia ([Draw] Tables=1) e icones A/X: so gera se ainda nao existirem, para nao trocar as suas.
$extras = foreach ($e in @(@('lod', 'lod_files.py'), @('icons', 'button_icons.py'))) {
    $dir = Join-Path $GamePath "sr2fix_files\$($e[0])"
    if (Test-Path -LiteralPath $dir) { "$($e[0]): mantido"; continue }
    if (-not (Get-Command python -ErrorAction SilentlyContinue)) { "$($e[0]): nao gerado (Python nao encontrado)"; continue }
    python -I (Join-Path $PSScriptRoot $e[1]) $GamePath | Out-Null
    if ($LASTEXITCODE) { "$($e[0]): falhou ao gerar (o jogo usa os originais)" } else { "$($e[0]): gerado" }
}

$manifest = [ordered]@{
    Installed     = (Get-Date).ToString('s')
    GamePath      = $GamePath
    Configuration = $Configuration
    Files         = @(
        [ordered]@{ File = 'dinput8.dll'; Sha256 = (Get-FileHash -LiteralPath $dstDll).Hash }
        [ordered]@{ File = 'sr2fix.ini'; Sha256 = $null }
    )
    Generated     = @('sr2fix.log', 'sr2fix.prev.log', 'crashes')
}
$manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $SR2FixRoot 'install-manifest.json') -Encoding UTF8

"SR2Fix instalado em: $GamePath"
"  dinput8.dll ($Configuration) copiado"
"  sr2fix.ini $iniAction"
"  fontes nitidas do HUD: $fontsAction"
"  arquivos opcionais: $($extras -join '; ')"
"Para desfazer: .\tools\uninstall.ps1"
