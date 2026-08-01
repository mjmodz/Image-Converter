param(
    [Parameter(Mandatory = $true)]
    [string]$Destination
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$destinationRoot = [System.IO.Path]::GetFullPath($Destination)
$includeRoot = Join-Path $destinationRoot "include"
$libraryRoot = Join-Path $destinationRoot "lib\x64\Release"
$avifToolRoot = Join-Path $destinationRoot "tools\avif"
$workRoot = Join-Path ([System.IO.Path]::GetTempPath()) "imageconverter-codecs"

function Reset-Directory([string]$Path) {
    if (Test-Path $Path) {
        Remove-Item $Path -Recurse -Force
    }
    New-Item $Path -ItemType Directory -Force | Out-Null
}

function Download-Archive([string]$Url, [string]$ArchivePath) {
    Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile $ArchivePath
    if (-not (Test-Path $ArchivePath)) {
        throw "The download did not create $ArchivePath."
    }
}

function Expand-NestedArchives([string]$Root) {
    for ($pass = 0; $pass -lt 5; ++$pass) {
        $archives = @(Get-ChildItem $Root -Recurse -File -Filter "*.zip")
        if ($archives.Count -eq 0) {
            break
        }

        $expandedAny = $false
        foreach ($archive in $archives) {
            $target = $archive.FullName + ".__expanded"
            if (Test-Path $target) {
                continue
            }
            New-Item $target -ItemType Directory -Force | Out-Null
            Expand-Archive -Path $archive.FullName -DestinationPath $target -Force
            $expandedAny = $true
        }
        if (-not $expandedAny) {
            break
        }
    }
}

function Find-BestFile([System.IO.FileInfo[]]$Candidates) {
    if (-not $Candidates -or $Candidates.Count -eq 0) {
        return $null
    }

    return $Candidates |
        Sort-Object -Property @(
            @{ Expression = {
                $path = $_.FullName.ToLowerInvariant()
                $score = 0
                if ($path.Contains("static")) { $score += 1000 }
                if ($path.Contains("x64") -or $path.Contains("amd64")) { $score += 300 }
                if ($path.Contains("release")) { $score += 200 }
                if ($path.Contains("shared") -or $path.Contains("dll")) { $score -= 1000 }
                $score
            }; Descending = $true },
            @{ Expression = { $_.Length }; Descending = $true }
        ) |
        Select-Object -First 1
}

function Copy-PublicHeaderTree([System.IO.FileInfo]$Header, [string]$FolderName) {
    $sourceFolder = $Header.Directory.FullName
    $targetFolder = Join-Path $includeRoot $FolderName
    Reset-Directory $targetFolder
    Copy-Item (Join-Path $sourceFolder "*") $targetFolder -Recurse -Force
}

Reset-Directory $workRoot
New-Item $includeRoot -ItemType Directory -Force | Out-Null
New-Item $libraryRoot -ItemType Directory -Force | Out-Null
New-Item $avifToolRoot -ItemType Directory -Force | Out-Null

try {
    # Official Google WebP Windows x64 package. It contains public headers and
    # Visual C++ libraries, so the Premake project can link WebP without CMake.
    $webpArchive = Join-Path $workRoot "libwebp-windows-x64.zip"
    $webpExtract = Join-Path $workRoot "webp"
    New-Item $webpExtract -ItemType Directory -Force | Out-Null
    Download-Archive "https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0-windows-x64.zip" $webpArchive
    Expand-Archive -Path $webpArchive -DestinationPath $webpExtract -Force

    $webpHeader = Get-ChildItem $webpExtract -Recurse -File -Filter "encode.h" |
        Where-Object { $_.Directory.Name -eq "webp" } |
        Select-Object -First 1
    if (-not $webpHeader) {
        throw "The official WebP package did not contain webp/encode.h."
    }
    Copy-PublicHeaderTree $webpHeader "webp"

    $webpLibrary = Find-BestFile @(Get-ChildItem $webpExtract -Recurse -File |
        Where-Object { $_.Name.ToLowerInvariant() -in @("libwebp.lib", "webp.lib") })
    if (-not $webpLibrary) {
        throw "The official WebP package did not contain a Visual C++ WebP library."
    }
    Copy-Item $webpLibrary.FullName (Join-Path $libraryRoot "webp.lib") -Force

    $sharpYuvLibrary = Find-BestFile @(Get-ChildItem $webpExtract -Recurse -File |
        Where-Object { $_.Name.ToLowerInvariant() -in @("libsharpyuv.lib", "sharpyuv.lib") })
    if ($sharpYuvLibrary) {
        Copy-Item $sharpYuvLibrary.FullName (Join-Path $libraryRoot "sharpyuv.lib") -Force
    }

    # Official libavif Windows releases contain statically linked avifenc.exe
    # and avifdec.exe, not developer .lib files. ImageConverter embeds these
    # tools as resources, extracts them to the temporary folder when needed,
    # and still ships as one executable.
    $avifArchive = Join-Path $workRoot "libavif-windows-artifacts.zip"
    $avifExtract = Join-Path $workRoot "avif-artifacts"
    New-Item $avifExtract -ItemType Directory -Force | Out-Null
    Download-Archive "https://github.com/AOMediaCodec/libavif/releases/download/v1.4.2/windows-artifacts.zip" $avifArchive

    $expectedAvifHash = "CB2D9FEA43DCBAB1D0707E3B37EB7B08070AD2FB60A2C188C39EC12382C0484A"
    $actualAvifHash = (Get-FileHash -Path $avifArchive -Algorithm SHA256).Hash.ToUpperInvariant()
    if ($actualAvifHash -ne $expectedAvifHash) {
        throw "The libavif Windows artifact checksum did not match the expected v1.4.2 release."
    }

    Expand-Archive -Path $avifArchive -DestinationPath $avifExtract -Force
    Expand-NestedArchives $avifExtract

    $avifEncoder = Find-BestFile @(Get-ChildItem $avifExtract -Recurse -File |
        Where-Object {
            $_.Extension.ToLowerInvariant() -eq ".exe" -and
            $_.BaseName.ToLowerInvariant().StartsWith("avifenc")
        })
    $avifDecoder = Find-BestFile @(Get-ChildItem $avifExtract -Recurse -File |
        Where-Object {
            $_.Extension.ToLowerInvariant() -eq ".exe" -and
            $_.BaseName.ToLowerInvariant().StartsWith("avifdec")
        })

    if (-not $avifEncoder -or -not $avifDecoder) {
        $foundExecutables = (Get-ChildItem $avifExtract -Recurse -File -Filter "*.exe" |
            Select-Object -ExpandProperty FullName) -join [Environment]::NewLine
        throw "The official libavif package did not contain avifenc.exe and avifdec.exe. Executables found:`n$foundExecutables"
    }

    Copy-Item $avifEncoder.FullName (Join-Path $avifToolRoot "avifenc.exe") -Force
    Copy-Item $avifDecoder.FullName (Join-Path $avifToolRoot "avifdec.exe") -Force
}
finally {
    if (Test-Path $workRoot) {
        Remove-Item $workRoot -Recurse -Force
    }
}
