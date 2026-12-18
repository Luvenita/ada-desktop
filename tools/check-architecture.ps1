# Enforces the unidirectional dependency rules described in docs/architecture.md
# (the C++ counterpart of bulletproof-react's `import/no-restricted-paths` ESLint rule).
#
#   shared layers (lib, config, components, stores)  ->  features  ->  app
#
# - Shared layers may include each other, never features/ or app/.
# - A feature may include shared layers, its own files and the application context app/app.h.
#   It may never include another feature: cross-feature work goes through App (app/app.cpp).
# - app/ may include everything.
# Exits with code 1 and lists every violation.
$ErrorActionPreference = 'Stop'
$src = Join-Path (Split-Path -Parent $PSScriptRoot) 'src'
$shared = @('lib', 'config', 'components', 'stores')
$violations = @()

foreach ($file in Get-ChildItem $src -Recurse -File -Include *.h, *.cpp) {
    $rel = $file.FullName.Substring($src.Length + 1).Replace('\', '/')
    $parts = $rel.Split('/')
    $layer = $parts[0]
    $feature = if ($layer -eq 'features') { $parts[1] } else { $null }

    $lineNo = 0
    foreach ($line in [IO.File]::ReadAllLines($file.FullName)) {
        $lineNo++
        if ($line -notmatch '^\s*#\s*include\s+"([^"]+)"') { continue }
        $inc = $Matches[1]
        if ($inc -eq 'pch.h') { continue }
        $incParts = $inc.Split('/')
        $incLayer = $incParts[0]
        $bad = $null

        if ($shared -contains $layer) {
            if ($incLayer -eq 'features' -or $incLayer -eq 'app') { $bad = "shared layer '$layer' must not depend on '$incLayer'" }
        } elseif ($layer -eq 'features') {
            if ($incLayer -eq 'app' -and $inc -ne 'app/app.h') { $bad = "features may only use the application context app/app.h" }
            elseif ($incLayer -eq 'features' -and $incParts[1] -ne $feature) { $bad = "feature '$feature' must not include feature '$($incParts[1])' (compose in app/)" }
        } elseif ($layer -ne 'app') {
            $bad = "unknown top-level folder '$layer'"
        }

        if (-not $bad -and -not (Test-Path (Join-Path $src $inc))) { $bad = "include target does not exist" }
        if ($bad) { $violations += "src/${rel}:${lineNo}: #include `"$inc`" - $bad" }
    }
}

if ($violations.Count) {
    $violations | ForEach-Object { Write-Host $_ -ForegroundColor Red }
    Write-Host "$($violations.Count) architecture violation(s)." -ForegroundColor Red
    exit 1
}
"Architecture check passed."
