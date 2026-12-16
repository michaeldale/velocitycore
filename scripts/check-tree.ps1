# Checks the repository without a compiler: required files, the version, record
# names and status lines, folder indexes, and links between documents.
[CmdletBinding()]
param()

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$problems = New-Object System.Collections.ArrayList

function Add-Problem([string]$Text) {
    [void]$problems.Add($Text)
}

function Read-Text([string]$Path) {
    return [System.IO.File]::ReadAllText($Path, [System.Text.Encoding]::UTF8)
}

$required = @(
    "README.md",
    "CHANGELOG.md",
    "PLAN.md",
    "CLAUDE.md",
    "include\velocitycore\build.h",
    "docs\STATUS.md",
    "docs\plans\README.md",
    "docs\decisions\README.md",
    "docs\issues\README.md",
    "docs\handoffs\README.md"
)
foreach ($name in $required) {
    if (-not (Test-Path -LiteralPath (Join-Path $repoRoot $name))) {
        Add-Problem "Missing file: $name"
    }
}
if ($problems.Count -gt 0) {
    $problems | ForEach-Object { Write-Host "FAIL  $_" }
    exit 1
}

# Version: build.h is the source; the changelog and README must agree.
$header = Read-Text (Join-Path $repoRoot "include\velocitycore\build.h")
$version = $null
if ($header -match '#define\s+VC_VERSION_STRING\s+"(\d+\.\d+\.\d+)"') {
    $version = $Matches[1]
    $parts = foreach ($part in "MAJOR", "MINOR", "PATCH") {
        if ($header -match "#define\s+VC_VERSION_$part\s+(\d+)") { $Matches[1] } else { "?" }
    }
    if (($parts -join ".") -ne $version) {
        Add-Problem "build.h: version numbers $($parts -join '.') do not match the string $version"
    }
} else {
    Add-Problem "build.h: VC_VERSION_STRING not found"
}
if ($version) {
    $changelog = Read-Text (Join-Path $repoRoot "CHANGELOG.md")
    $entry = [regex]::Match($changelog, '(?m)^## (\d+\.\d+\.\d+) - (not yet released|\d{4}-\d{2}-\d{2})\s*$')
    if (-not $entry.Success) {
        Add-Problem "CHANGELOG.md: no version entry"
    } elseif ($entry.Groups[1].Value -ne $version) {
        Add-Problem "CHANGELOG.md: top entry is $($entry.Groups[1].Value), build.h says $version"
    }
    $readme = Read-Text (Join-Path $repoRoot "README.md")
    if ($readme -notmatch ("(?m)^## Current version: " + [regex]::Escape($version) + "(?![\d.])")) {
        Add-Problem "README.md: 'Current version' is not $version"
    }
}

# Records: dated name, a status under the title, and a line in the folder index.
$statusPattern = '^Status: (open|in progress|accepted|done|parked|unreproduced|superseded by )'
foreach ($folder in "plans", "decisions", "issues", "handoffs") {
    $path = Join-Path $repoRoot "docs\$folder"
    $index = Read-Text (Join-Path $path "README.md")
    foreach ($file in Get-ChildItem -LiteralPath $path -Filter "*.md") {
        if ($file.Name -eq "README.md") { continue }
        $where = "docs\$folder\$($file.Name)"
        if ($folder -ne "plans" -and $file.Name -notmatch '^\d{4}-\d{2}-\d{2}-[a-z0-9.-]+\.md$') {
            Add-Problem "${where}: name must be YYYY-MM-DD-topic.md"
        }
        $lines = @((Read-Text $file.FullName) -split "\r?\n" | Where-Object { $_.Trim() })
        if ($lines.Count -lt 2 -or $lines[1] -cnotmatch $statusPattern) {
            Add-Problem "${where}: the line under the title must be a known 'Status:'"
        }
        if (-not $index.Contains("($($file.Name))")) {
            Add-Problem "${where}: not listed in docs\$folder\README.md"
        }
    }
}

# Links to files in this repository must resolve. Code samples are skipped.
$documents = @(Get-ChildItem -LiteralPath $repoRoot -Filter "*.md")
$documents += @(Get-ChildItem -LiteralPath (Join-Path $repoRoot "docs") -Filter "*.md" -Recurse)
$dashes = "[" + [char]0x2013 + [char]0x2014 + "]"
foreach ($file in $documents) {
    $where = $file.FullName.Substring($repoRoot.Length + 1)
    $text = Read-Text $file.FullName
    if ($text -match $dashes) {
        Add-Problem "${where}: contains an en dash or em dash"
    }
    $text = [regex]::Replace($text, '(?ms)^```.*?^```', '')
    foreach ($link in [regex]::Matches($text, '\]\(([^)\s]+)\)')) {
        $target = ($link.Groups[1].Value -split '#')[0]
        if (-not $target -or $target -match '^[a-z]+:') { continue }
        if (-not (Test-Path -LiteralPath (Join-Path $file.DirectoryName $target))) {
            Add-Problem "${where}: broken link to $target"
        }
    }
}

if ($problems.Count -gt 0) {
    $problems | ForEach-Object { Write-Host "FAIL  $_" }
    exit 1
}
Write-Host "check-tree passed: version $version, $($documents.Count) documents"
exit 0
