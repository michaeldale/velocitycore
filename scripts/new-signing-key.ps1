# Makes the key that signs releases, once. Writes the private half to -Path, which must be
# outside the repository, and prints the public half for release_key.h. Keep a copy of the
# file somewhere safe: without it, no installed VelocityCore can be updated any more.
# Run build.ps1 first: it makes vcsign.
[CmdletBinding()]
param([Parameter(Mandatory = $true)][string]$Path)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$signer = Join-Path $repoRoot "build\work\vcsign.exe"
if (-not (Test-Path -LiteralPath $signer)) { throw "Run build.ps1 first: it makes vcsign.exe" }
$Path = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)
if ($Path.StartsWith("$repoRoot\", [StringComparison]::OrdinalIgnoreCase)) { throw "Choose a place outside the repository" }
if (Test-Path -LiteralPath $Path) { throw "$Path is there already. It is not replaced." }

$bytes = New-Object byte[] 32
$random = [Security.Cryptography.RandomNumberGenerator]::Create()
$random.GetBytes($bytes)
$random.Dispose()
$before = $env:VC_SIGNING_KEY
try {
    $env:VC_SIGNING_KEY = -join ($bytes | ForEach-Object { $_.ToString("x2") })
    $public = "$(& $signer public)".Trim()
    if ($LASTEXITCODE -or $public -notmatch '^[0-9a-f]{64}$') { throw "vcsign could not use the key" }
    [IO.File]::WriteAllText($Path, "VC_SIGNING_KEY=$env:VC_SIGNING_KEY`r`n", [Text.Encoding]::ASCII)
} finally {
    $env:VC_SIGNING_KEY = $before
}
"Private key: $Path. Show it to nobody, and keep a copy."
"Public key, for VC_RELEASE_PUBLIC_KEY_HEX in include\velocitycore\release_key.h:"
$public
