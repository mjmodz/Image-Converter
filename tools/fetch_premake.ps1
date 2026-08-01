param(
    [Parameter(Mandatory = $true)]
    [string]$Destination
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$version = "5.0.0-beta2"
$url = "https://github.com/premake/premake-core/releases/download/v$version/premake-$version-windows.zip"
$destinationPath = [System.IO.Path]::GetFullPath($Destination)
$workRoot = Join-Path ([System.IO.Path]::GetTempPath()) "imageconverter-premake-$version"
$zipPath = Join-Path $workRoot "premake.zip"
$extractPath = Join-Path $workRoot "extract"

if (Test-Path $workRoot) {
    Remove-Item $workRoot -Recurse -Force
}
New-Item $workRoot -ItemType Directory -Force | Out-Null
New-Item $extractPath -ItemType Directory -Force | Out-Null

try {
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $zipPath
    Expand-Archive -Path $zipPath -DestinationPath $extractPath -Force

    $premakeExe = Get-ChildItem $extractPath -Recurse -File -Filter "premake5.exe" |
        Select-Object -First 1
    if (-not $premakeExe) {
        throw "The downloaded Premake archive did not contain premake5.exe."
    }

    if (Test-Path $destinationPath) {
        Remove-Item $destinationPath -Recurse -Force
    }
    New-Item $destinationPath -ItemType Directory -Force | Out-Null
    Copy-Item $premakeExe.FullName (Join-Path $destinationPath "premake5.exe") -Force
}
finally {
    if (Test-Path $workRoot) {
        Remove-Item $workRoot -Recurse -Force
    }
}
