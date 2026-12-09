# Applies Cashout's MinGW compatibility fix to the VST3 SDK checkout.
#
# The SDK only special-cases MSVC for aligned allocation and falls back to
# std::aligned_alloc, which MinGW's standard library does not provide. Windows
# has _aligned_malloc/_aligned_free (in <malloc.h>) for both MSVC and MinGW, so
# the fix is to include MinGW in the existing MSVC branches.
#
# Idempotent. Run after cloning external/vst3sdk:
#   powershell -File scripts/patch_vst3sdk.ps1
#
# The SDK is a dependency, not project source: the patch is documented here and
# in docs/VST3_PARAMETER_AUTOMATION.md instead of being committed into it.

param([string]$SdkDir = (Join-Path $PSScriptRoot '..\external\vst3sdk'))

$ErrorActionPreference = 'Stop'
$file = Join-Path $SdkDir 'public.sdk\source\vst\utility\alignedalloc.h'
if (-not (Test-Path $file)) { throw "alignedalloc.h not found in $SdkDir" }

$text = Get-Content -LiteralPath $file -Raw
$original = $text

$text = $text.Replace("#ifdef _MSC_VER`r`n#include <malloc.h>", "#if defined(_MSC_VER) || defined(__MINGW32__)`r`n#include <malloc.h>")
$text = $text.Replace("#elif defined(_MSC_VER)`r`n`tdata = _aligned_malloc", "#elif defined(_MSC_VER) || defined(__MINGW32__)`r`n`tdata = _aligned_malloc")
$text = $text.Replace("#if defined(_MSC_VER)`r`n`t`t_aligned_free", "#if defined(_MSC_VER) || defined(__MINGW32__)`r`n`t`t_aligned_free")

if ($text -eq $original) {
    Write-Host "already patched (or nothing to patch): $file"
} else {
    [IO.File]::WriteAllText($file, $text)
    Write-Host "patched: $file"
}
