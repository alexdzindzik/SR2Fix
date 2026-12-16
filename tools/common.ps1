# Funcoes comuns dos scripts do SR2Fix (Windows PowerShell 5.1).
Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$script:SR2FixRoot = Split-Path -Parent $PSScriptRoot

function Find-SR2GamePath {
    # Registro da Steam -> libraryfolders.vdf -> appmanifest_9480.acf
    $steam = $null
    foreach ($key in 'HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam') {
        $item = Get-ItemProperty -Path $key -ErrorAction SilentlyContinue
        if ($item -and $item.PSObject.Properties['SteamPath']) { $steam = $item.SteamPath -replace '/', '\'; break }
        if ($item -and $item.PSObject.Properties['InstallPath']) { $steam = $item.InstallPath; break }
    }
    if (-not $steam) { throw 'Steam nao encontrada no registro. Use -GamePath.' }
    $libs = @($steam)
    $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
    if (Test-Path -LiteralPath $vdf) {
        foreach ($m in [regex]::Matches((Get-Content -LiteralPath $vdf -Raw), '"path"\s+"((?:[^"\\]|\\.)*)"')) {
            $libs += ($m.Groups[1].Value -replace '\\\\', '\')
        }
    }
    foreach ($lib in ($libs | Select-Object -Unique)) {
        $acf = Join-Path $lib 'steamapps\appmanifest_9480.acf'
        if (-not (Test-Path -LiteralPath $acf)) { continue }
        $dir = 'Saints Row 2'
        if ((Get-Content -LiteralPath $acf -Raw) -match '"installdir"\s+"([^"]+)"') { $dir = $Matches[1] }
        $game = Join-Path $lib "steamapps\common\$dir"
        if (Test-Path -LiteralPath (Join-Path $game 'SR2_pc.exe')) { return $game }
    }
    throw 'Saints Row 2 (Steam) nao encontrado. Use -GamePath.'
}

function Assert-GameNotRunning {
    if (Get-Process -Name 'SR2_pc' -ErrorAction SilentlyContinue) { throw 'Feche o Saints Row 2 antes de continuar.' }
}

function Test-IsSR2FixFile([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return $false }
    return ((Get-Item -LiteralPath $Path).VersionInfo.ProductName -eq 'SR2Fix')
}
