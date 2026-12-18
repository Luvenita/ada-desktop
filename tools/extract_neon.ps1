# Splits a Neon text answer containing "FILE: <path>" lines followed by fenced code blocks
# into files under the project root. Only paths inside src/ are accepted.
param([Parameter(Mandatory)][string]$InputFile)
$root = Split-Path -Parent $PSScriptRoot
$lines = Get-Content -LiteralPath $InputFile -Encoding UTF8
$current = $null; $inCode = $false; $buf = New-Object System.Collections.Generic.List[string]
foreach ($l in $lines) {
  if (-not $inCode -and $l -match '^\s*(\*\*)?FILE:\s*`?([^`*\s]+)`?') { $current = $Matches[2].Trim(); continue }
  if (-not $inCode -and $l -match '^\s*```' -and $current) { $inCode = $true; $buf.Clear(); continue }
  if ($inCode -and $l -match '^\s*```\s*$') {
    $inCode = $false
    $rel = $current -replace '/', '\'
    if ($rel -notmatch '^src\\[A-Za-z0-9_\\-]+\.(cpp|h)$') { Write-Warning "skipped path: $current"; $current = $null; continue }
    $dst = Join-Path $root $rel
    [IO.File]::WriteAllText($dst, ($buf -join "`r`n") + "`r`n", (New-Object Text.UTF8Encoding $false))
    "wrote $rel ($($buf.Count) lines)"
    $current = $null; continue
  }
  if ($inCode) { $buf.Add($l) }
}
