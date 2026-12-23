<#
.SYNOPSIS
    빌드를 성공할 때까지 몇 번 재시도하고, 이어서 테스트를 돌린다.

.DESCRIPTION
    이 머신에서는 병렬 빌드 중 코드와 무관한 컴파일러 오류가 간헐적으로 납니다
    (임시 파일 소실, ICE - docs/11-BUILD-AND-RELEASE.md 9장).

    직렬 빌드(-j 1)는 그 오류를 피하지만 느립니다. Ninja 는 증분 빌드이고
    실패한 컴파일 단위는 다음 실행에서 다시 컴파일되므로, 높은 병렬도로 몇 번
    재시도하는 편이 전체 시간이 짧습니다. 실패한 명령의 산출물은 Ninja 가 완료로
    기록하지 않으니, 깨진 오브젝트 파일이 링크에 섞일 수는 없습니다.

    재시도가 계속 실패하면 그때는 진짜 코드 오류입니다 - 컴파일러 오류는 같은
    파일에서 반복되지 않고, 코드 오류는 반복됩니다.

    cmake / ctest 는 PATH 가 아니라 CMakeCache.txt 에서 찾습니다. CLion 번들
    도구는 PATH 에 없고, 경로에 버전 번호를 박으면 안 됩니다 (AGENTS.md).
    찾지 못하면 실행하지 않고 멈춥니다 - 못 찾은 것을 "통과" 로 보고하면
    테스트가 돌지 않았는데 돌았다고 믿게 됩니다.

    ★ 이 파일은 UTF-8 with BOM 으로 저장해야 합니다. Windows PowerShell 5.1 은
      BOM 이 없으면 .ps1 을 시스템 ANSI 코드페이지(한글 Windows = 949)로 읽어
      한글이 깨지고, 깨진 문자가 문자열 따옴표를 망가뜨려 파싱이 실패합니다.

.PARAMETER Dir
    빌드 디렉터리. 기본 cmake-build-debug

.PARAMETER Attempts
    최대 시도 횟수. 기본 5

.PARAMETER NoTest
    빌드만 하고 테스트는 건너뛴다.

.EXAMPLE
    .\scripts\build.ps1
    .\scripts\build.ps1 -Attempts 8
    .\scripts\build.ps1 -NoTest
#>
param(
    [string]$Dir = "cmake-build-debug",
    [int]$Attempts = 5,
    [switch]$NoTest
)

$ErrorActionPreference = "Continue"
$scriptVersion = "2026-09-23.3"

$cachePath = Join-Path $Dir "CMakeCache.txt"
if (-not (Test-Path $cachePath)) {
    Write-Host "[build] $Dir 에 CMakeCache.txt 가 없습니다. CLion 에서 한 번 구성하십시오." -ForegroundColor Red
    exit 2
}

# 캐시에 기록된 절대 경로를 쓴다. 마지막으로 성공한 구성이 쓴 값이다.
function Get-CacheValue([string]$name) {
    $pattern = "^" + [regex]::Escape($name) + "="
    $hit = Select-String -Path $cachePath -Pattern $pattern -ErrorAction SilentlyContinue |
           Select-Object -First 1
    if (-not $hit) { return $null }
    return ($hit.Line -split "=", 2)[1]
}

function Resolve-Tool([string]$cacheKey, [string]$exeName, [string]$nextTo) {
    $fromCache = Get-CacheValue $cacheKey
    if ($fromCache -and (Test-Path $fromCache)) { return $fromCache }
    if ($nextTo -and (Test-Path $nextTo)) {
        $sibling = Join-Path (Split-Path -Parent $nextTo) $exeName
        if (Test-Path $sibling) { return $sibling }
    }
    $onPath = Get-Command $exeName -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    return $null
}

$cmake = Resolve-Tool "CMAKE_COMMAND:INTERNAL" "cmake.exe" $null
if (-not $cmake) {
    Write-Host "[build] cmake 를 찾지 못했습니다. CMakeCache.txt 의 CMAKE_COMMAND 를 확인하십시오." -ForegroundColor Red
    exit 2
}

$ctest = Resolve-Tool "CMAKE_CTEST_COMMAND:INTERNAL" "ctest.exe" $cmake

Write-Host "[build] script $scriptVersion" -ForegroundColor DarkGray
Write-Host "[build] cmake $cmake" -ForegroundColor DarkGray
if ($ctest) { Write-Host "[build] ctest $ctest" -ForegroundColor DarkGray }

$sw = [Diagnostics.Stopwatch]::StartNew()
$ok = $false

for ($i = 1; $i -le $Attempts; $i++) {
    Write-Host ""
    Write-Host "[build] attempt $i / $Attempts" -ForegroundColor Cyan
    & $cmake --build $Dir
    if ($LASTEXITCODE -eq 0) {
        $ok = $true
        $secs = [int]$sw.Elapsed.TotalSeconds
        Write-Host "[build] OK - $i 회 시도, $secs 초" -ForegroundColor Green
        break
    }
    Write-Host "[build] $i 회차 실패. 같은 파일에서 계속 실패하면 코드 오류입니다." -ForegroundColor Yellow
}

if (-not $ok) {
    Write-Host ""
    Write-Host "[build] $Attempts 회 모두 실패했습니다." -ForegroundColor Red
    Write-Host "        같은 파일, 같은 줄에서 반복 실패했다면 코드 오류입니다."
    Write-Host "        매번 다른 곳에서 죽었다면 환경 문제입니다. docs/11-BUILD-AND-RELEASE.md 9장"
    exit 1
}

if ($NoTest) { exit 0 }

if (-not $ctest) {
    Write-Host ""
    Write-Host "[test] ctest 를 찾지 못했습니다. 테스트를 돌리지 않았습니다." -ForegroundColor Red
    Write-Host "       CMakeCache.txt 의 CMAKE_CTEST_COMMAND 를 확인하십시오."
    exit 2
}

Write-Host ""
Write-Host "[test] ctest" -ForegroundColor Cyan
$LASTEXITCODE = 0
& $ctest --test-dir $Dir --output-on-failure
$testExit = $LASTEXITCODE
if ($testExit -ne 0) {
    Write-Host ""
    Write-Host "[test] 실패 (종료 코드 $testExit)." -ForegroundColor Red
    Write-Host "       det_golden_portfolio 가 깨졌다면 동작이 바뀐 것입니다."
    Write-Host "       BAD_COMMAND 는 테스트 실패가 아니라 실행 파일이 뜨지 못한 것입니다."
    Write-Host "       docs/10-TESTING.md, docs/11-BUILD-AND-RELEASE.md 9.0"
    exit 1
}

$total = [int]$sw.Elapsed.TotalSeconds
Write-Host ""
Write-Host "[test] 전부 통과 - 총 $total 초" -ForegroundColor Green
