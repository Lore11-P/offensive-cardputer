# Host test runner for firmware/components/orbit_bitchat.
#
# Phases:
#   1. verify_packet.py --self-test      structure, padding, TLV, peerID, Ed25519
#   2. --gen + one CLI run per vector    proves the file/--hex interface and exit codes
#   3. TweetNaCl cross-check             vendored crypto vs. the official signing scheme
#   4. protocol_host                     the real BitchatProtocol.cpp, ESP-IDF stubbed
#   5. vector feed                       firmware verdicts vs. the official client's
#
# Nothing here builds the firmware, flashes, or touches COM5.
#
#   powershell -ExecutionPolicy Bypass -File tests\run_host_test.ps1
#   powershell -ExecutionPolicy Bypass -File tests\run_host_test.ps1 -KeepVectors
#
# Exit code: 0 mechanical phases passed, 1 something in phases 1-4 failed.
# Phase 5 divergences are reported (WARN) but do not fail the run: they are
# protocol findings for a human, not a broken test setup.

[CmdletBinding()]
param(
    [switch]$KeepVectors,
    [string]$Python = 'python'
)

$ErrorActionPreference = 'Continue'
$tests = $PSScriptRoot
$component = Split-Path -Parent $tests
$failures = 0
$findings = 0

function Section([string]$title) {
    Write-Host ''
    Write-Host "== $title" -ForegroundColor Cyan
}
function Pass([string]$msg) { Write-Host "  PASS  $msg" -ForegroundColor Green }
function Fail([string]$msg) { Write-Host "  FAIL  $msg" -ForegroundColor Red; $script:failures++ }
function Warn([string]$msg) { Write-Host "  WARN  $msg" -ForegroundColor Yellow; $script:findings++ }
function Skip([string]$msg) { Write-Host "  SKIP  $msg" -ForegroundColor DarkGray }
function Note([string]$msg) { Write-Host "        $msg" -ForegroundColor DarkGray }

$verify = Join-Path $tests 'verify_packet.py'
if (-not (Test-Path $verify)) {
    Write-Host "verify_packet.py not found in $tests" -ForegroundColor Red
    exit 1
}

# ---------------------------------------------------------------- 1. self-test
Section '1. protocol validator self-test'
& $Python $verify --self-test
if ($LASTEXITCODE -ne 0) { Fail 'verify_packet.py --self-test' }
else { Pass 'all synthetic vectors classified as expected' }

# ------------------------------------------------- 2. vector generation + CLI
Section '2. generate vectors and run each one through the CLI'
$vectors = Join-Path $env:TEMP 'orbit-bitchat-host'
if (Test-Path $vectors) { Remove-Item $vectors -Recurse -Force }
& $Python $verify --gen $vectors | Out-Null
$index = @()
if ($LASTEXITCODE -ne 0) {
    Fail 'could not generate vectors'
} else {
    $index = Get-Content (Join-Path $vectors 'index.json') -Raw | ConvertFrom-Json
    $bad = 0
    foreach ($case in $index) {
        $expectOk = ($case.expect -ne 'error')
        $extra = @()
        if ($case.check.sign_pub) { $extra += @('--sign-pub', $case.check.sign_pub) }
        if ($case.check.noise_pub) { $extra += @('--noise-pub', $case.check.noise_pub) }
        & $Python $verify --hex $case.hex @extra *> $null
        $gotOk = ($LASTEXITCODE -eq 0)
        if ($gotOk -ne $expectOk) {
            $bad++
            Write-Host ("        {0}: expected exit {1}, got {2}" -f $case.name, [int](-not $expectOk), [int](-not $gotOk))
        }
    }
    if ($bad -eq 0) {
        Pass ("{0} vectors round-tripped through file/--hex with the right exit code" -f $index.Count)
    } else {
        Fail ("{0}/{1} vectors had the wrong exit code" -f $bad, $index.Count)
    }
}

# ------------------------------------------------------- 3. TweetNaCl vs spec
Section '3. vendored TweetNaCl cross-check'
$gcc = Get-Command gcc -ErrorAction SilentlyContinue
$gxx = Get-Command g++ -ErrorAction SilentlyContinue
$naclObj = $null
if (-not $gcc -or -not $gxx) {
    Skip 'no gcc/g++ on PATH: C phases not run'
} else {
    $work = Join-Path $env:TEMP 'bc-nacl'
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    $naclObj = Join-Path $work 'tweetnacl.o'
    $puffObj = Join-Path $work 'puff.o'
    $naclExe = Join-Path $work 'nacl_host.exe'

    & $gcc.Source -O2 -c (Join-Path $component 'third_party\tweetnacl.c') -o $naclObj 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Fail 'third_party/tweetnacl.c does not compile with gcc'
        $naclObj = $null
    } else {
        Pass 'third_party/tweetnacl.c compiles'
        $nm = Get-Command nm -ErrorAction SilentlyContinue
        $hasSha256 = $false
        if ($nm) {
            $syms = & $nm.Source $naclObj 2>$null
            $hasSha256 = [bool]($syms | Select-String 'crypto_hash_sha256_tweet')
        }
        if ($hasSha256) {
            Pass 'tweetnacl.c exports crypto_hash_sha256_tweet'
        } else {
            Skip 'tweetnacl.c has SHA-512 only; peerID uses mbedtls_sha256 (as the firmware does)'
        }

        & $gcc.Source -O2 -c (Join-Path $component 'third_party\puff.c') -o $puffObj 2>&1 | Out-Null
        if ($LASTEXITCODE -ne 0) {
            Fail 'third_party/puff.c does not compile with gcc'
            $puffObj = $null
        } else {
            Pass 'third_party/puff.c compiles'
        }

        $defines = @()
        if ($hasSha256) { $defines += '-DHAVE_SHA256' }
        & $gxx.Source -O2 -std=c++17 -I (Join-Path $component 'third_party') @defines `
            (Join-Path $tests 'nacl_host.cpp') $naclObj -o $naclExe 2>&1 | Out-Null
        if ($LASTEXITCODE -ne 0) {
            Fail 'nacl_host.cpp does not link against tweetnacl.o'
        } else {
            Pass 'nacl_host.cpp links against tweetnacl.o'
            foreach ($name in @('announce_orbit', 'announce_preimage_250')) {
                $j = & $Python $verify --emit $name | ConvertFrom-Json
                if (-not $j) { Fail "emit $name"; continue }

                $sig = & $naclExe sign $j.sk $j.preimage
                if ($sig -eq $j.sig) { Pass "$name : TweetNaCl reproduces the packet signature" }
                else { Fail "$name : signature mismatch (preimage model or crypto differs)" }

                & $naclExe open $j.sign_pub $j.preimage $j.sig | Out-Null
                if ($LASTEXITCODE -eq 0) { Pass "$name : crypto_sign_open accepts it" }
                else { Fail "$name : crypto_sign_open rejects a valid signature" }

                & $naclExe open $j.sign_pub $j.preimage ('00' + $j.sig.Substring(2)) | Out-Null
                if ($LASTEXITCODE -ne 0) { Pass "$name : crypto_sign_open rejects a tampered signature" }
                else { Fail "$name : crypto_sign_open accepted a tampered signature" }
            }
        }
    }
}

# ---------------------------------------------------- 4. the real protocol code
Section '4. BitchatProtocol.cpp on the host (ESP-IDF stubbed)'
$proto = Join-Path $component 'src\BitchatProtocol.cpp'
if (-not (Test-Path $proto)) {
    Skip 'src/BitchatProtocol.cpp not found'
} elseif (-not $gxx -or -not $naclObj) {
    Skip 'needs g++ and tweetnacl.o from phase 3'
} else {
    $work = Join-Path $env:TEMP 'bc-nacl'
    $ph = Join-Path $work 'protocol_host.exe'
    $srcs = @((Join-Path $tests 'protocol_host.cpp'), $proto, $naclObj)
    $puff = Join-Path $component 'third_party\puff.c'
    if (Test-Path $puff) {
        $puffObj = Join-Path $work 'puff.o'
        & $gcc.Source -O2 -c $puff -o $puffObj 2>&1 | Out-Null
        if ($LASTEXITCODE -eq 0) {
            $srcs += $puffObj
        } else {
            Warn 'third_party/puff.c does not compile with gcc'
        }
    }
    & $gxx.Source -O2 -std=c++17 -I (Join-Path $component 'include') `
        -I (Join-Path $component 'third_party') -I (Join-Path $tests 'stubs') `
        @srcs -o $ph 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Fail 'protocol_host.cpp does not build'
    } else {
        Pass 'protocol_host.cpp builds against BitchatProtocol.cpp'
        $selfOut = & $ph selftest
        $selfOut | Where-Object { $_ -like 'FAIL*' } | ForEach-Object { Write-Host "        $_" -ForegroundColor Red }
        if ($LASTEXITCODE -eq 0) { Pass 'protocol_host selftest' }
        else { Fail 'protocol_host selftest' }

        $built = @{}
        foreach ($line in (& $ph build)) {
            $split = $line.IndexOf(' ')
            if ($split -gt 0) { $built[$line.Substring(0, $split)] = $line.Substring($split + 1) }
        }
        if (-not $built['ANNOUNCE'] -or -not $built['SIGN_PUB']) {
            Fail 'protocol_host build produced no packet'
        } else {
            foreach ($kind in @('ANNOUNCE', 'MESSAGE', 'MESSAGE_80')) {
                if (-not $built[$kind]) { Fail "protocol_host build: missing $kind"; continue }
                $check = & $Python $verify --hex $built[$kind] `
                    --sign-pub $built['SIGN_PUB'] --noise-pub $built['NOISE_PUB']
                if ($LASTEXITCODE -eq 0 -and ($check | Select-String 'OK\s+SIG')) {
                    Pass "firmware-built $kind verifies with the official rules"
                } else {
                    Fail "firmware-built $kind does not verify"
                    $check | Select-String 'ERROR|WARN|SKIP' | ForEach-Object { Write-Host "        $_" }
                }
            }
            $derived = & $Python $verify --hex $built['ANNOUNCE'] *> $null
            Note ("keys: peerID {0}  announce {1} B" -f $built['PEERID'], ($built['ANNOUNCE'].Length / 2))
        }

        # ------------------------------------------------ 5. official vectors
        Section '5. firmware verdict on each official vector'
        if (-not $index.Count) {
            Skip 'no vectors to feed'
        } else {
            $diverged = 0
            foreach ($case in $index) {
                & $ph feed $case.hex *> $null
                $accepted = ($LASTEXITCODE -eq 0)
                $want = [bool]$case.fw
                if ($accepted -ne $want) {
                    $diverged++
                    $firmware = if ($accepted) { 'ACCEPT' } else { 'REJECT' }
                    $official = if ($want) { 'ACCEPT' } else { 'REJECT' }
                    Warn ("{0}: firmware={1} official={2} -- {3}" -f $case.name, $firmware, $official, $case.note)
                }
            }
            if ($diverged -eq 0) {
                Pass ("{0} vectors: firmware agrees with the official client" -f $index.Count)
            } else {
                Note ("{0}/{1} vectors diverge, see WARN lines above" -f $diverged, $index.Count)
                Note 'MESSAGE vectors run in a fresh process with no cached ANNOUNCE: REJECT is the designed policy; the announce->message path is covered by protocol_host selftest.'
            }
        }
    }
}

# ------------------------------------------------------------------- summary
Section 'summary'
if (-not $KeepVectors -and (Test-Path $vectors)) { Remove-Item $vectors -Recurse -Force }
Write-Host ("  failures: {0}   protocol findings: {1}" -f $failures, $findings)
if ($failures -eq 0) {
    Write-Host '  host tests OK' -ForegroundColor Green
    exit 0
}
Write-Host '  host tests FAILED' -ForegroundColor Red
exit 1
