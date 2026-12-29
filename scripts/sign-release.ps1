# Writes SIGNED.TXT beside a release zip: its size and SHA-256 under an Ed25519
# signature. VCUPDATE.EXE installs nothing without it. Upload both to the release.
#
# The private key is VC_SIGNING_KEY in the environment, or that line in the file named by
# VC_SIGNING_KEY_FILE (new-signing-key.ps1 makes one). It is never printed and never on a
# command line. It must belong to the public key in include\velocitycore\release_key.h.
# Run build.ps1 or package.ps1 first: they make vcsign.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Zip,
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$Build,
    # The public test key, for run-update.ps1 only.
    [switch]$TestKey
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$signer = Join-Path $repoRoot "build\work\vcsign.exe"
if (-not (Test-Path -LiteralPath $signer)) { throw "Run build.ps1 first: it makes vcsign.exe" }
$Zip = (Resolve-Path -LiteralPath $Zip).Path
$name = Split-Path -Leaf $Zip
if ($name -cne "VelocityCore-$Version-win32.zip") { throw "The update server needs the name VelocityCore-$Version-win32.zip, not $name" }

$header = Get-Content -Raw -LiteralPath (Join-Path $repoRoot "include\velocitycore\release_key.h")
$pattern = if ($TestKey) { 'VC_RELEASE_TEST_KEY_HEX "([0-9a-f]{64})"' } else { 'VC_RELEASE_PUBLIC_KEY_HEX "([0-9a-f]{64})"' }
if ($header -notmatch $pattern) {
    throw "There is no release key in release_key.h yet. Make one with new-signing-key.ps1."
}
$public = $Matches[1]

$before = $env:VC_SIGNING_KEY
try {
    if ($TestKey) {
        $env:VC_SIGNING_KEY = "56656c6f63697479436f726520757064617465207465737473206f6e6c792121"
    } elseif (-not $env:VC_SIGNING_KEY -and $env:VC_SIGNING_KEY_FILE) {
        $line = @(Get-Content -LiteralPath $env:VC_SIGNING_KEY_FILE | Where-Object { $_ -match '^VC_SIGNING_KEY=' })
        if ($line.Count -eq 1) { $env:VC_SIGNING_KEY = ($line[0] -split '=', 2)[1].Trim() }
    }
    if ("$env:VC_SIGNING_KEY" -notmatch '^[0-9a-fA-F]{64}$') {
        throw "Set VC_SIGNING_KEY, or VC_SIGNING_KEY_FILE to the file that has it."
    }
    if ("$(& $signer public)".Trim() -ne $public) {
        throw "VC_SIGNING_KEY does not belong to the public key in release_key.h. Nothing was signed."
    }
    $body = @("[VelocityCoreRelease]", "Schema=1", "App=velocitycore", "Version=$Version", "Build=$Build", "",
        "[Family.win32]", "File=$name", "Size=$((Get-Item -LiteralPath $Zip).Length)",
        "Sha256=$((Get-FileHash -Algorithm SHA256 -LiteralPath $Zip).Hash.ToLowerInvariant())", "", "") -join "`r`n"
    $unsigned = Join-Path $repoRoot "build\work\signed.body"
    [IO.File]::WriteAllText($unsigned, $body, [Text.Encoding]::ASCII)
    $signature = "$(& $signer sign $unsigned)".Trim()
    if ($LASTEXITCODE -or $signature -notmatch '^[0-9a-f]{128}$') { throw "vcsign could not sign" }
    & $signer verify $public $signature $unsigned | Out-Null
    if ($LASTEXITCODE) { throw "The new signature is not valid" }
} finally {
    $env:VC_SIGNING_KEY = $before # null removes it
}
$signed = Join-Path (Split-Path -Parent $Zip) "SIGNED.TXT"
[IO.File]::WriteAllText($signed, $body + "[Signature]`r`nEd25519=$signature`r`n", [Text.Encoding]::ASCII)
"$signed, for $name"
