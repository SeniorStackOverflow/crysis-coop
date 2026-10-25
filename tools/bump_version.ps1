<#
The next version, by the rules of Docs/VERSIONING.md:

  -Patch                 fixes only: 0.12.3 -> 0.12.4 (refused past x.y.9: make it a minor)
  -Minor -Title "..."    something new: 0.12.3 -> 0.13.0, the minor's one-line name
  -Major -Title "..."    1.0 and later: 0.13.2 -> 1.0.0
  -Set 0.12.0 -Title ""  a given version (it must be newer; a .0 needs -Title)
  -WhatIf                say what it would do, change nothing

Writes the version into CMakeLists.txt (project(Coop VERSION a.b.c.0)) and adds its
heading to CHANGELOG.md: a minor or major gets a section of its own with a first line
to fill in, a patch a line under its minor. tools/package.ps1 refuses a version whose
line is not filled in (still "(what changes for the players)").
#>
param(
    [switch]$Patch,
    [switch]$Minor,
    [switch]$Major,
    [string]$Set,
    [string]$Title,
    [switch]$WhatIf
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$cmakePath = Join-Path $root 'CMakeLists.txt'
$changelogPath = Join-Path $root 'CHANGELOG.md'
$placeholder = '(what changes for the players)'
$maxPatch = 9

if ((@($Patch, $Minor, $Major) | Where-Object { $_ }).Count + [int][bool]$Set -ne 1) {
    throw 'Say one of -Patch, -Minor, -Major or -Set <version>.'
}

# the files as they are (their line ends kept)
$cmake = [IO.File]::ReadAllText($cmakePath)
$m = [regex]::Match($cmake, 'project\(Coop\s+VERSION\s+(\d+)\.(\d+)\.(\d+)(\.\d+)?')
if (-not $m.Success) { throw "No 'project(Coop VERSION ...)' in $cmakePath" }
$cur = @([int]$m.Groups[1].Value, [int]$m.Groups[2].Value, [int]$m.Groups[3].Value)
$curText = $cur -join '.'

# (in PowerShell "," binds tighter than "+": the sums in parentheses)
if ($Patch) { $new = @($cur[0], $cur[1], ($cur[2] + 1)) }
elseif ($Minor) { $new = @($cur[0], ($cur[1] + 1), 0) }
elseif ($Major) { $new = @(($cur[0] + 1), 0, 0) }
else {
    $s = [regex]::Match($Set, '^(\d+)\.(\d+)\.(\d+)$')
    if (-not $s.Success) { throw "-Set takes major.minor.patch, e.g. 0.12.0 (got '$Set')" }
    $new = @([int]$s.Groups[1].Value, [int]$s.Groups[2].Value, [int]$s.Groups[3].Value)
}
$newText = $new -join '.'

# newer than the current one (the launcher never installs an older version)
$newer = $false
for ($i = 0; $i -lt 3; $i++) { if ($new[$i] -ne $cur[$i]) { $newer = $new[$i] -gt $cur[$i]; break } }
if (-not $newer) { throw "$newText is not newer than $curText" }
if ($new | Where-Object { $_ -gt 65535 }) { throw "$newText does not fit a Windows file version (each part under 65536)" }
if ($new[2] -gt $maxPatch) {
    throw ("{0} would be patch number {1}: at most {2} patches per minor. Make it {3}.{4}.0 (-Minor -Title ""...""), a fix pack if it only fixes things" -f $newText, $new[2], $maxPatch, $new[0], ($new[1] + 1))
}
$isMinor = $new[2] -eq 0
if ($isMinor -and -not $Title) { throw "$newText starts a new minor (or major): give it its one-line name with -Title" }

# the changelog: a minor's section after the intro (before the first "## "), a
# patch's line right under its minor's heading
$log = [IO.File]::ReadAllText($changelogPath)
$nl = if ($log.Contains("`r`n")) { "`r`n" } else { "`n" }
if ($log -match ('\*\*' + [regex]::Escape($newText) + '\*\*')) { throw "CHANGELOG.md has $newText already" }
$date = (Get-Date).ToString('yyyy-MM-dd')
if ($isMinor) {
    $first = [regex]::Match($log, '(?m)^## ')
    if (-not $first.Success) { throw 'CHANGELOG.md has no "## " section to put the new one before' }
    $dash = [char]0x2014   # (this file stays ASCII: PowerShell 5.1 reads it in the ANSI code page)
    $section = "## $($new[0]).$($new[1]) $dash $Title ($date)$nl- **$newText** $placeholder$nl$nl"
    $log = $log.Insert($first.Index, $section)
} else {
    # (the heading's text without its line end: on a CRLF file ".*$" took the CR in)
    $head = [regex]::Match($log, '(?m)^## ' + [regex]::Escape("$($new[0]).$($new[1])") + ' [^\r\n]*')
    if (-not $head.Success) { throw "CHANGELOG.md has no section '## $($new[0]).$($new[1]) ...' for the patch" }
    $at = $head.Index + $head.Length
    $log = $log.Insert($at, "$nl- **$newText** $placeholder")
}
$cmake = $cmake.Substring(0, $m.Index) + ($m.Value -replace '\d+\.\d+\.\d+(\.\d+)?$', "$newText.0") + $cmake.Substring($m.Index + $m.Length)

if ($WhatIf) {
    Write-Host "$curText -> $newText (would write CMakeLists.txt and CHANGELOG.md)"
    exit 0
}
[IO.File]::WriteAllText($cmakePath, $cmake)
[IO.File]::WriteAllText($changelogPath, $log, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "$curText -> $newText. Now: the changelog line(s) under $newText in CHANGELOG.md, commit, build_coop.bat, tests, tools\package.ps1."
