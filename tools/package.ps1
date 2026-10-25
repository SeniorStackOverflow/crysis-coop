<#
Builds the release archive dist\Crysis-Coop-v<version>.zip:

  install.bat, install.ps1, install_linux.py, README.md, LICENSE.txt
  Mods\Coop\  Bin32\Coop.dll, CrysisCoop.exe (the launcher; the installer
              copies it into the game folder), CrysisCoop.png (its icon for
              Linux menus), Game\ (scripts, configs),
              info.xml, logo.jpg, README*.md, uninstall.ps1, LICENSE.txt

No game files: the installer builds the co-op levels from the player's own
copy of Crysis.

And the automatic update (see Launcher/Update.cpp) in dist\update-v<version>\:
  Crysis-Coop-v<version>-update.bin  every file of Mods\Coop above
  update.txt                         version, package, size, SHA-256, signed
                                     with the release key (tools/update_key.ps1);
                                     without the key it is not written
tools\publish_update.ps1 puts them on the update server, and both go into
the GitHub release as well.

  -Dll       the built Coop.dll (default: build\Bin32\Coop.dll, or the
             Visual Studio generator's build\Bin32\Release\Coop.dll)
  -Version   default: the project version in CMakeLists.txt
  -AllowDirty  a test package from a working tree with uncommitted changes

A release (Docs/VERSIONING.md) has its line in CHANGELOG.md, nothing it ships is
outside the commit, and Coop.dll's build id is that commit: all three are checked.
#>
param(
    [string]$Dll,
    [string]$Version,
    [switch]$AllowDirty
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path

if (-not $Version) {
    $cmake = Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw
    $Version = [regex]::Match($cmake, 'project\(Coop\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)').Groups[1].Value
}
# the changelog has this version's line, filled in (tools/bump_version.ps1 leaves a placeholder)
$changelog = Get-Content -LiteralPath (Join-Path $root 'CHANGELOG.md') -Raw -Encoding UTF8
$line = [regex]::Match($changelog, '(?m)^- \*\*' + [regex]::Escape($Version) + '\*\*(.*)$')
if (-not $line.Success) { throw "CHANGELOG.md has no line for $Version (- **$Version** ...): see Docs/VERSIONING.md" }
if ($line.Groups[1].Value -match 'what changes for the players') { throw "CHANGELOG.md: write the line for $Version first" }
# committed: what ships (Mod\, the code, the installer) has no change or new file
# outside the commit (a test package: -AllowDirty, never published)
$shipped = @('Mod', 'Code', 'Launcher', 'Installer', 'CMakeLists.txt', 'info.xml.in', 'project.h.in', 'build_id.h.in')
if (-not $AllowDirty) {
    $dirty = git -C $root status --porcelain -- @shipped
    if ($LASTEXITCODE -ne 0) { throw 'git status failed (is git on the PATH?)' }
    if ($dirty) { throw "Changes outside the commit (commit the release first, or -AllowDirty for a test package):`n$($dirty -join "`n")" }
}
if (-not $Dll) {
    $Dll = @('build\Bin32\Coop.dll', 'build\Bin32\Release\Coop.dll') | ForEach-Object { Join-Path $root $_ } |
        Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
}
if (-not $Dll -or -not (Test-Path -LiteralPath $Dll)) { throw "Coop.dll not found - build the mod first." }
# built from this very commit: its build id (CoopBuildId.cpp) is the bare HEAD,
# not "<an older commit>" or "<commit>+changes" - build_coop.bat after the commit
if (-not $AllowDirty) {
    $head = (git -C $root rev-parse --short HEAD | Out-String).Trim()
    $bytes = [IO.File]::ReadAllBytes($Dll)
    $text = [Text.Encoding]::GetEncoding(28591).GetString($bytes)
    if (-not $head -or $text.IndexOf($head + [char]0) -lt 0) {
        $changed = [regex]::Match($text, '([0-9a-f]{7,12}\+changes)\x00')
        $built = if ($changed.Success) { $changed.Groups[1].Value + ' (with changes not in a commit)' } else { 'another commit, or none' }
        throw "Coop.dll was not built from HEAD $head (it was built from $built): run build_coop.bat after the commit"
    }
}
# the launcher is built next to the DLL
$Launcher = Join-Path (Split-Path -Parent $Dll) 'CrysisCoop.exe'
if (-not (Test-Path -LiteralPath $Launcher)) { throw "CrysisCoop.exe not found next to $Dll - build the mod first." }

$name = "Crysis-Coop-v$Version"
$dist = Join-Path $root 'dist'
$stage = Join-Path $dist $name
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
$mod = Join-Path $stage 'Mods\Coop'
New-Item -ItemType Directory -Force -Path (Join-Path $mod 'Bin32') | Out-Null

Copy-Item -LiteralPath $Dll -Destination (Join-Path $mod 'Bin32\Coop.dll')
Copy-Item -LiteralPath $Launcher -Destination (Join-Path $mod 'CrysisCoop.exe')
Copy-Item -LiteralPath (Join-Path $root 'Launcher\CrysisCoop.png') -Destination $mod
Copy-Item -LiteralPath (Join-Path $root 'Mod\Game') -Destination $mod -Recurse
Get-ChildItem -LiteralPath (Join-Path $root 'Mod') -File | Copy-Item -Destination $mod
Copy-Item -LiteralPath (Join-Path $root 'Installer\uninstall.ps1') -Destination $mod
Copy-Item -LiteralPath (Join-Path $root 'LICENSE.txt') -Destination $mod
Copy-Item -LiteralPath (Join-Path $root 'logo.jpg') -Destination $mod
(Get-Content -LiteralPath (Join-Path $root 'info.xml.in') -Raw).
    Replace('${CMAKE_PROJECT_NAME}', 'Coop').Replace('${COOP_MOD_VERSION}', $Version).
    Replace('${CMAKE_PROJECT_DESCRIPTION}', 'Crysis co-op campaign').
    Replace('${CMAKE_PROJECT_HOMEPAGE_URL}', 'https://github.com/SeniorStackOverflow/crysis-coop') |
    Set-Content -LiteralPath (Join-Path $mod 'info.xml') -Encoding UTF8

foreach ($f in 'install.bat', 'install.ps1', 'install_linux.py') { Copy-Item -LiteralPath (Join-Path $root "Installer\$f") -Destination $stage }
Copy-Item -LiteralPath (Join-Path $root 'LICENSE.txt') -Destination $stage
Copy-Item -LiteralPath (Join-Path $root 'Mod\README.md') -Destination (Join-Path $stage 'README.md')

$zip = Join-Path $dist "$name.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
# not Compress-Archive: Windows PowerShell 5.1 writes "\" into the entry names
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, 'Create')
try {
    Get-ChildItem -LiteralPath $stage -Recurse -File | ForEach-Object {
        $entry = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $entry, 'Optimal') | Out-Null
    }
} finally {
    $archive.Dispose()
}
Write-Host "$zip ($([math]::Round((Get-Item -LiteralPath $zip).Length / 1MB, 2)) MB)"

# ---- the automatic update: "CCUP1\n", the file count, then per file the
# path length, the path (UTF-8, '/'), the size, the bytes (u32 little endian)
$updateDir = Join-Path $dist "update-v$Version"
if (Test-Path -LiteralPath $updateDir) { Remove-Item -LiteralPath $updateDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $updateDir | Out-Null
$files = @(Get-ChildItem -LiteralPath $mod -Recurse -File)
$stream = New-Object IO.MemoryStream
$writer = New-Object IO.BinaryWriter($stream)
$writer.Write([Text.Encoding]::ASCII.GetBytes("CCUP1`n"))
$writer.Write([uint32]$files.Count)
foreach ($f in $files) {
    $path = [Text.Encoding]::UTF8.GetBytes($f.FullName.Substring($mod.Length + 1).Replace('\', '/'))
    $bytes = [IO.File]::ReadAllBytes($f.FullName)
    $writer.Write([uint32]$path.Length)
    $writer.Write($path)
    $writer.Write([uint32]$bytes.Length)
    $writer.Write($bytes)
}
$writer.Flush()
$package = "Crysis-Coop-v$Version-update.bin"
$packageBytes = $stream.ToArray()
[IO.File]::WriteAllBytes((Join-Path $updateDir $package), $packageBytes)
$sha = -join ([Security.Cryptography.SHA256]::Create().ComputeHash($packageBytes) | ForEach-Object { $_.ToString('x2') })
$body = "Crysis Coop update`nversion $Version`npackage $package`nsize $($packageBytes.Length)`nsha256 $sha`n"

$keyFile = Join-Path $env:USERPROFILE '.crysis-coop\update_signing_key.bin'
if (Test-Path -LiteralPath $keyFile) {
    Add-Type -AssemblyName System.Core
    $key = [Security.Cryptography.CngKey]::Import([IO.File]::ReadAllBytes($keyFile), [Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
    $ecdsa = New-Object Security.Cryptography.ECDsaCng($key)
    $ecdsa.HashAlgorithm = [Security.Cryptography.CngAlgorithm]::Sha256
    $signature = -join ($ecdsa.SignData([Text.Encoding]::ASCII.GetBytes($body)) | ForEach-Object { $_.ToString('x2') })
    [IO.File]::WriteAllBytes((Join-Path $updateDir 'update.txt'), [Text.Encoding]::ASCII.GetBytes("$body" + "signature $signature`n"))
    Write-Host "$updateDir ($($files.Count) files, $([math]::Round($packageBytes.Length / 1MB, 2)) MB, signed)"
} else {
    Write-Warning "No release key ($keyFile): update.txt is not written, the launchers will not take this version by themselves."
}
